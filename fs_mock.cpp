#include "fs_mock.h"
#include "module.h"
#include "ipc.h"
#include <cstdio>
#include <cstring>

static int  g_inited_pid = -1;
static int  g_ops        = 0;
static int  g_mock_files = 1;
static int  g_mock_used  = 1;
static char g_mock_data[64] = "hello solus (mock)";

static void update_top_line(PCB& self, const char* last_op) {
    char met[METRICS_TEXT];
    snprintf(met, sizeof(met), "files %d blocks %d/128 open 0 ops %d last %s",
             g_mock_files, g_mock_used, g_ops, last_op);
    kern_metrics(self, met);
}

static void send_fs_reply(PCB& self, const Message& req, int16_t status,
                          int32_t arg1, int32_t arg2, const char* text) {
    Message r;
    memset(&r, 0, sizeof(r));
    r.type   = FS_REPLY;
    r.msg_id = req.msg_id;
    r.status = status;
    r.arg1   = arg1;
    r.arg2   = arg2;
    if (text) strncpy(r.payload, text, sizeof(r.payload) - 1);
    ipc_send(self.pid, req.src_pid, r);
}

static void fs_mock_step(PCB& self) {
    if (g_inited_pid != self.pid) {
        g_inited_pid = self.pid;
        g_ops = 0;
        // 32 kernel blocks * 256 B = 8192 B (128 FS blocks x 64 B)
        int r = kern_mem_alloc(self, 32);
        kern_trace(self, r == 0 ? "fs_mock started: 128 blocks x 64 B ready"
                                : "fs_mock started: RAM-disk alloc failed");
        update_top_line(self, "INIT");
    }

    Message m;
    if (ipc_receive(self.pid, &m, true) != 1) return;

    char log_buf[TRACE_TEXT];
    g_ops++;

    switch (m.type) {
        case FS_CREATE:
            g_mock_files++;
            snprintf(log_buf, sizeof(log_buf), "FS_CREATE '%s'", m.name);
            kern_trace(self, log_buf);
            update_top_line(self, "CREATE");
            snprintf(log_buf, sizeof(log_buf), "OK: created '%s'", m.name);
            send_fs_reply(self, m, 0, 0, 0, log_buf);
            break;

        case FS_DELETE:
            if (g_mock_files > 0) g_mock_files--;
            if (g_mock_used > 0) g_mock_used--;
            snprintf(log_buf, sizeof(log_buf), "FS_DELETE '%s'", m.name);
            kern_trace(self, log_buf);
            update_top_line(self, "DELETE");
            snprintf(log_buf, sizeof(log_buf), "OK: deleted '%s'", m.name);
            send_fs_reply(self, m, 0, 0, 0, log_buf);
            break;

        case FS_RENAME:
            snprintf(log_buf, sizeof(log_buf), "FS_RENAME '%s' -> '%s'", m.name, m.payload);
            kern_trace(self, log_buf);
            update_top_line(self, "RENAME");
            snprintf(log_buf, sizeof(log_buf), "OK: renamed '%s' -> '%s'", m.name, m.payload);
            send_fs_reply(self, m, 0, 0, 0, log_buf);
            break;

        case FS_OPEN:
            snprintf(log_buf, sizeof(log_buf), "FS_OPEN '%s' -> fd=1", m.name);
            kern_trace(self, log_buf);
            update_top_line(self, "OPEN");
            send_fs_reply(self, m, 0, 1, 0, "OK: opened fd=1");
            break;

        case FS_CLOSE:
            snprintf(log_buf, sizeof(log_buf), "FS_CLOSE fd=%d", m.arg1);
            kern_trace(self, log_buf);
            update_top_line(self, "CLOSE");
            send_fs_reply(self, m, 0, 0, 0, "OK: closed");
            break;

        case FS_WRITE:
            strncpy(g_mock_data, m.payload, sizeof(g_mock_data) - 1);
            g_mock_data[sizeof(g_mock_data) - 1] = '\0';
            if (g_mock_used < 128) g_mock_used++;
            snprintf(log_buf, sizeof(log_buf), "FS_WRITE fd=%d len=%d", m.arg1, m.arg2);
            kern_trace(self, log_buf);
            update_top_line(self, "WRITE");
            snprintf(log_buf, sizeof(log_buf), "OK: %d bytes written", m.arg2);
            send_fs_reply(self, m, 0, m.arg2, 0, log_buf);
            break;

        case FS_READ:
            snprintf(log_buf, sizeof(log_buf), "FS_READ fd=%d", m.arg1);
            kern_trace(self, log_buf);
            update_top_line(self, "READ");
            send_fs_reply(self, m, 0, (int32_t)strlen(g_mock_data), 0, g_mock_data);
            break;

        case FS_LIST:
            kern_trace(self, "FS_LIST");
            update_top_line(self, "LIST");
            // arg2 = 1 means more reply lines follow; arg2 = 0 means final line
            send_fs_reply(self, m, 0, 0, 1, "NAME             SIZE   FIRST_BLK");
            send_fs_reply(self, m, 0, 1, 0, "notes            18 B   0");
            break;

        case FS_MAP:
            kern_trace(self, "FS_MAP");
            update_top_line(self, "MAP");
            send_fs_reply(self, m, 0, 0, 1, "RAM-disk block map ('#' used, '.' free)");
            send_fs_reply(self, m, 0, 1, 1, "  0-31  [#...............................]");
            send_fs_reply(self, m, 0, 2, 1, " 32-63  [................................]");
            send_fs_reply(self, m, 0, 3, 1, " 64-95  [................................]");
            send_fs_reply(self, m, 0, 4, 1, " 96-127 [................................]");
            snprintf(log_buf, sizeof(log_buf), "used %d/128 blocks", g_mock_used);
            send_fs_reply(self, m, 0, 5, 0, log_buf);
            break;

        case FS_STAT:
            kern_trace(self, "FS_STAT");
            update_top_line(self, "STAT");
            snprintf(log_buf, sizeof(log_buf), "files: %d | used: %d/128 | free: %d | open fds: 0 | ops: %d",
                     g_mock_files, g_mock_used, 128 - g_mock_used, g_ops);
            send_fs_reply(self, m, 0, 0, 0, log_buf);
            break;

        default:
            send_fs_reply(self, m, -3, 0, 0, "ERR: unknown FS command");
            break;
    }
}

void register_fs_mock() {
    // Starts with 0 initial blocks because fs_mock_step allocates 32 blocks via KERN_MEM_ALLOC
    Module m = { "fs", "RAM-disk file system (mock stub)", 0, fs_mock_step, nullptr, 0 };
    module_register(m);
}