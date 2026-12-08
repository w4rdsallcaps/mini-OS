// fs_server.cpp - User-level File System Server task ("fs").
#include <cstdio>
#include <cstring>
#include "fs_server.h"
#include "fs_core.h"
#include "fs_files.h"
#include "fs_telemetry.h"
#include "module.h"
#include "ipc.h"
#include "config.h"

static const int FS_RAMDISK_KBLOCKS =
    (FS_NUM_BLOCKS * FS_BLOCK_SIZE + MEM_BLOCK_SIZE - 1) / MEM_BLOCK_SIZE;
static const int FS_CHUNK_MAX       = (int)sizeof(Message::payload) - 1;
static const int FS_MAP_ROW         = 32;
static const int FS_LS_LINE_MAX     = 60;

static int g_inited_pid = -1;
static int g_ops        = 0;

// ---------- Reply & Telemetry Helpers ----------

static void copy_field(char* dst, int dst_size, const char* src, int src_size) {
    int n = 0;
    while (n < src_size && n < dst_size - 1 && src[n] != '\0') { dst[n] = src[n]; n++; }
    dst[n] = '\0';
}

static const char* err_text(int code) {
    switch (code) {
        case ERR_NOTFOUND: return "not found";
        case ERR_EXISTS:   return "already exists";
        case ERR_NOSPACE:  return "disk full";
        case ERR_BADFD:    return "bad file descriptor";
        case ERR_DIRFULL:  return "directory full";
        case ERR_BUSY:     return "busy (file open / too many open files)";
        case ERR_NAME:     return "invalid name";
    }
    return "error";
}

static void send_reply(PCB& self, const Message& req, int status,
                       int arg1, int arg2, const char* text) {
    Message r;
    memset(&r, 0, sizeof(r));
    r.type    = FS_REPLY;
    r.src_pid = (uint16_t)self.pid;
    r.dst_pid = req.src_pid;
    r.msg_id  = req.msg_id;
    r.status  = (int16_t)status;
    r.arg1    = arg1;
    r.arg2    = arg2;
    if (text) copy_field(r.payload, (int)sizeof(r.payload), text, (int)strlen(text));
    ipc_send(self.pid, req.src_pid, r);
}

static void send_error(PCB& self, const Message& req, int code, const char* detail) {
    char buf[64];
    if (detail && detail[0]) snprintf(buf, sizeof(buf), "ERR: %s %s", err_text(code), detail);
    else                     snprintf(buf, sizeof(buf), "ERR: %s", err_text(code));
    send_reply(self, req, code, 0, 0, buf);
}

static void report(PCB& self, const char* last_op) {
    int files = 0, used = 0, total = 0;
    fs_stats(&files, &used, &total);
    fs_telemetry_update_top(self, files, used, total, fs_open_count(), g_ops, last_op);
}

static int used_blocks() {
    int f = 0, u = 0, t = 0;
    fs_stats(&f, &u, &t);
    return u;
}

// ---------- File Management Handlers ----------

static void do_create(PCB& self, const Message& req) {
    char name[FS_MAX_NAME + 1];
    copy_field(name, (int)sizeof(name), req.name, (int)sizeof(req.name));
    char q[FS_MAX_NAME + 3];
    snprintf(q, sizeof(q), "'%.15s'", name);

    int rc = fs_create(name);
    if (rc != FS_OK) { send_error(self, req, rc, q); return; }

    int idx = fs_find(name);
    const DirEntry* e = fs_dir_entry(idx);
    char buf[64];
    snprintf(buf, sizeof(buf), "OK: created %s", q);
    send_reply(self, req, 0, 0, 0, buf);
    fs_telemetry_trace_create(self, name, e ? e->first_block : -1);
}

static void do_delete(PCB& self, const Message& req) {
    char name[FS_MAX_NAME + 1];
    copy_field(name, (int)sizeof(name), req.name, (int)sizeof(req.name));
    char q[FS_MAX_NAME + 3];
    snprintf(q, sizeof(q), "'%.15s'", name);

    int idx = fs_find(name);
    if (idx < 0)         { send_error(self, req, ERR_NOTFOUND, q); return; }
    if (fs_is_open(idx)) { send_error(self, req, ERR_BUSY, q); return; }

    int before = used_blocks();
    int rc = fs_delete(name);
    if (rc != FS_OK) { send_error(self, req, rc, q); return; }
    int freed = before - used_blocks();

    char buf[64];
    snprintf(buf, sizeof(buf), "OK: deleted %s", q);
    send_reply(self, req, 0, 0, 0, buf);
    fs_telemetry_trace_delete(self, name, freed);
}

static void do_rename(PCB& self, const Message& req) {
    char oldn[FS_MAX_NAME + 1];
    copy_field(oldn, (int)sizeof(oldn), req.name, (int)sizeof(req.name));
    char q[FS_MAX_NAME + 3];
    snprintf(q, sizeof(q), "'%.15s'", oldn);

    int idx = fs_find(oldn);
    if (idx < 0)         { send_error(self, req, ERR_NOTFOUND, q); return; }
    if (fs_is_open(idx)) { send_error(self, req, ERR_BUSY, q); return; }

    int newlen = 0;
    while (newlen < (int)sizeof(req.payload) && req.payload[newlen] != '\0') newlen++;
    if (newlen == 0 || newlen >= FS_MAX_NAME) { send_error(self, req, ERR_NAME, nullptr); return; }
    char newn[FS_MAX_NAME];
    copy_field(newn, (int)sizeof(newn), req.payload, newlen);

    int rc = fs_rename(oldn, newn);
    if (rc != FS_OK) {
        char qn[FS_MAX_NAME + 3];
        snprintf(qn, sizeof(qn), "'%.15s'", newn);
        send_error(self, req, rc, rc == ERR_EXISTS ? qn : q);
        return;
    }

    char buf[64];
    snprintf(buf, sizeof(buf), "OK: renamed '%.15s' -> '%.15s'", oldn, newn);
    send_reply(self, req, 0, 0, 0, buf);
    fs_telemetry_trace_rename(self, oldn, newn);
}

// ---------- File I/O Handlers ----------

static void do_open(PCB& self, const Message& req) {
    char name[FS_MAX_NAME + 1];
    copy_field(name, (int)sizeof(name), req.name, (int)sizeof(req.name));
    char q[FS_MAX_NAME + 3];
    snprintf(q, sizeof(q), "'%.15s'", name);

    int fd = fs_open(name, req.arg1);
    if (fd < 0) { send_error(self, req, fd, q); return; }

    char buf[64];
    snprintf(buf, sizeof(buf), "OK: opened fd=%d", fd);
    send_reply(self, req, 0, fd, 0, buf);
    fs_telemetry_trace_open(self, name, fd);
}

static void do_close(PCB& self, const Message& req) {
    int fd = req.arg1;
    int rc = fs_close(fd);
    if (rc != FS_OK) {
        char d[24];
        snprintf(d, sizeof(d), "(fd=%d)", fd);
        send_error(self, req, rc, d);
        return;
    }
    send_reply(self, req, 0, 0, 0, "OK: closed");
    fs_telemetry_trace_close(self, fd);
}

static void do_write(PCB& self, const Message& req) {
    int fd  = req.arg1;
    int len = req.arg2;
    if (len < 0) len = 0;
    if (len > FS_CHUNK_MAX) len = FS_CHUNK_MAX;

    int n = fs_write(fd, req.payload, len);
    if (n < 0) {
        char d[24];
        snprintf(d, sizeof(d), "(fd=%d)", fd);
        send_error(self, req, n, d);
        return;
    }

    char buf[64];
    snprintf(buf, sizeof(buf), "OK: %d bytes written", n);
    send_reply(self, req, 0, n, 0, buf);
    fs_telemetry_trace_rw(self, true, fd, n);
}

static void do_read(PCB& self, const Message& req) {
    int fd  = req.arg1;
    int max = req.arg2;
    if (max < 0) max = 0;
    if (max > FS_CHUNK_MAX) max = FS_CHUNK_MAX;

    Message r;
    memset(&r, 0, sizeof(r));
    int n = fs_read(fd, r.payload, max);
    if (n < 0) {
        char d[24];
        snprintf(d, sizeof(d), "(fd=%d)", fd);
        send_error(self, req, n, d);
        return;
    }
    r.payload[n] = '\0';

    r.type    = FS_REPLY;
    r.src_pid = (uint16_t)self.pid;
    r.dst_pid = req.src_pid;
    r.msg_id  = req.msg_id;
    r.status  = 0;
    r.arg1    = n;
    r.arg2    = 0;
    ipc_send(self.pid, req.src_pid, r);
    fs_telemetry_trace_rw(self, false, fd, n);
}

// ---------- Directory & Disk Inspection Handlers ----------

static void do_list(PCB& self, const Message& req) {
    const DirEntry* active[FS_MAX_FILES];
    int count = 0;
    for (int i = 0; i < FS_MAX_FILES; i++) {
        const DirEntry* e = fs_dir_entry(i);
        if (e && e->in_use) active[count++] = e;
    }

    if (count == 0) {
        send_reply(self, req, 0, 0, 0, "");
        return;
    }

    if (req.arg1 == 1) {
        send_reply(self, req, 0, 0, 1, "NAME             SIZE   FIRST_BLK");
        for (int i = 0; i < count; i++) {
            const DirEntry* e = active[i];
            char size[16], first[12], buf[64];
            snprintf(size, sizeof(size), "%d B", e->size);
            if (e->first_block < 0) snprintf(first, sizeof(first), "-");
            else                    snprintf(first, sizeof(first), "%d", e->first_block);
            snprintf(buf, sizeof(buf), "%-16.15s %-6s %s", e->name, size, first);
            send_reply(self, req, 0, i + 1, (i + 1 < count) ? 1 : 0, buf);
        }
        return;
    }

    char buf[64];
    int len = 0;
    int line = 0;
    buf[0] = '\0';
    for (int i = 0; i < count; i++) {
        const char* name = active[i]->name;
        int nlen = (int)strlen(name);
        if (nlen > FS_LS_LINE_MAX) nlen = FS_LS_LINE_MAX;

        if (len > 0 && len + 2 + nlen > FS_LS_LINE_MAX) {
            send_reply(self, req, 0, line++, 1, buf);
            len = 0;
            buf[0] = '\0';
        }
        if (len > 0) {
            buf[len++] = ' ';
            buf[len++] = ' ';
        }
        memcpy(buf + len, name, (size_t)nlen);
        len += nlen;
        buf[len] = '\0';
    }
    send_reply(self, req, 0, line, 0, buf);
}

static void do_map(PCB& self, const Message& req) {
    send_reply(self, req, 0, 0, 1, "RAM-disk block map ('#' used, '.' free)");

    int row = 1;
    for (int start = 0; start < FS_NUM_BLOCKS; start += FS_MAP_ROW) {
        int end = start + FS_MAP_ROW - 1;
        if (end >= FS_NUM_BLOCKS) end = FS_NUM_BLOCKS - 1;
        char bits[FS_MAP_ROW + 1];
        int k = 0;
        for (int b = start; b <= end; b++) bits[k++] = fs_block_state(b);
        bits[k] = '\0';
        char buf[64];
        snprintf(buf, sizeof(buf), "%3d-%-3d [%s]", start, end, bits);
        send_reply(self, req, 0, row++, 1, buf);
    }

    int used = used_blocks();
    char buf[64];
    snprintf(buf, sizeof(buf), "used %d/%d blocks (%d/%d B)",
             used, FS_NUM_BLOCKS, used * FS_BLOCK_SIZE, FS_NUM_BLOCKS * FS_BLOCK_SIZE);
    send_reply(self, req, 0, row, 0, buf);
}

static void do_stat(PCB& self, const Message& req) {
    int files = 0, used = 0, total = 0;
    fs_stats(&files, &used, &total);
    char buf[64];
    snprintf(buf, sizeof(buf), "files: %d | used: %d/%d | free: %d | open fds: %d | ops: %d",
             files, used, total, total - used, fs_open_count(), g_ops);
    send_reply(self, req, 0, 0, 0, buf);
}

// ---------- Server Task & Module Registration ----------

static void fs_step(PCB& self) {
    if (g_inited_pid != self.pid) {
        g_inited_pid = self.pid;
        if (kern_mem_alloc(self, FS_RAMDISK_KBLOCKS) != 0) {
            char msg[64];
            snprintf(msg, sizeof(msg), "fs init failed: need %d free memory block(s)", FS_RAMDISK_KBLOCKS);
            kern_trace(self, msg);
            kern_metrics(self, msg);
            self.burst_left = 0;
            return;
        }
        fs_format();
        fs_files_reset();
        g_ops = 0;
        char msg[64];
        snprintf(msg, sizeof(msg), "fs started: RAM-disk %d blocks x %d B ready",
                 FS_NUM_BLOCKS, FS_BLOCK_SIZE);
        kern_trace(self, msg);
        report(self, "INIT");
    }

    Message req;
    if (ipc_receive(self.pid, &req, true) != 1) return;

    g_ops++;
    const char* last = "UNKNOWN";
    switch (req.type) {
        case FS_CREATE: do_create(self, req); last = "CREATE"; break;
        case FS_DELETE: do_delete(self, req); last = "DELETE"; break;
        case FS_RENAME: do_rename(self, req); last = "RENAME"; break;
        case FS_OPEN:   do_open(self, req);   last = "OPEN";   break;
        case FS_CLOSE:  do_close(self, req);  last = "CLOSE";  break;
        case FS_WRITE:  do_write(self, req);  last = "WRITE";  break;
        case FS_READ:   do_read(self, req);   last = "READ";   break;
        case FS_LIST:   do_list(self, req);   last = "LIST";   break;
        case FS_MAP:    do_map(self, req);    last = "MAP";    break;
        case FS_STAT:   do_stat(self, req);   last = "STAT";   break;
        default:
            send_reply(self, req, ERR_NOTFOUND, 0, 0, "ERR: unknown FS command");
            break;
    }
    report(self, last);
}

void register_fs_module() {
    Module m = { "fs", "RAM-disk file system (fs_server)", 0, fs_step, nullptr, 0 };
    module_register(m);
}
