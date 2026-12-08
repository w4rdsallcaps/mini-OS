#include "fs_shell.h"
#include "ipc.h"
#include "module.h"
#include "kernel.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <climits>
#include <string>
#include <vector>

static const int SHELL_PID       = 1;
static const int CHUNK_MAX       = 63; // sizeof(Message::payload) - 1
static const int OPEN_MODE_RDWR  = 0;  // matches FS_MODE_RDWR in fs_files.h
static const int OPEN_MODE_READ  = 1;  // matches FS_MODE_READ in fs_files.h
static const int OPEN_MODE_WRITE = 2;  // matches FS_MODE_WRITE in fs_files.h

static const char* CLR_OK        = "\x1b[32m";
static const char* CLR_ERR       = "\x1b[31m";
static const char* CLR_RST       = "\x1b[0m";

enum SeqMode { SEQ_NONE = 0, SEQ_WRITE, SEQ_CAT };
static SeqMode     g_seq_mode    = SEQ_NONE;
static int         g_seq_step    = 0;       // 1 = OPEN, 2 = READ/WRITE loop, 3 = CLOSE
static int         g_seq_fd      = -1;
static std::string g_seq_data;
static size_t      g_seq_offset  = 0;
static int         g_seq_total   = 0;
static int         g_fs_pid      = 0;

void fs_shell_abort() {
    g_seq_mode   = SEQ_NONE;
    g_seq_step   = 0;
    g_seq_fd     = -1;
    g_seq_offset = 0;
    g_seq_total  = 0;
    g_seq_data.clear();
}

static bool is_fs_command(const std::string& cmd) {
    return cmd == "touch" || cmd == "rm"    || cmd == "mv"    ||
           cmd == "open"  || cmd == "close" || cmd == "write" ||
           cmd == "cat"   || cmd == "ls"    || cmd == "fsmap" ||
           cmd == "fsstat";
}

static bool send_fs_msg(int dst_pid, uint8_t type, int32_t arg1, int32_t arg2,
                        const char* name, const char* payload, int len = -1) {
    Message msg;
    memset(&msg, 0, sizeof(msg));
    msg.type = type;
    msg.arg1 = arg1;
    msg.arg2 = arg2;
    if (name) snprintf(msg.name, sizeof(msg.name), "%s", name);
    if (payload) {
        if (len >= 0) {
            if (len > CHUNK_MAX) len = CHUNK_MAX;
            memcpy(msg.payload, payload, (size_t)len);
            msg.payload[len] = '\0';
        } else {
            snprintf(msg.payload, sizeof(msg.payload), "%s", payload);
        }
    }
    return ipc_send(SHELL_PID, dst_pid, msg) == IPC_OK;
}

static bool valid_name(const std::string& s, const char* cmd) {
    if (s.empty() || (int)s.size() >= MAX_NAME) {
        printf("%s%s: filename must be 1..%d characters%s\n", CLR_ERR, cmd, MAX_NAME - 1, CLR_RST);
        return false;
    }
    return true;
}

static void print_fs_reply(const Message& m) {
    if (m.status < 0 || strncmp(m.payload, "ERR:", 4) == 0) {
        printf("\r\x1b[K%s%s%s\n", CLR_ERR, m.payload, CLR_RST);
    } else if (strncmp(m.payload, "OK:", 3) == 0) {
        printf("\r\x1b[K%s%s%s\n", CLR_OK, m.payload, CLR_RST);
    } else {
        printf("\r\x1b[K%s\n", m.payload);
    }
}

static void block_shell_for_fs() {
    PCB* sh = proc_find(SHELL_PID);
    if (sh) proc_block(sh, "reply:fs");
}

static bool send_next_write_chunk() {
    size_t rem = g_seq_data.size() - g_seq_offset;
    int chunk = (rem > (size_t)CHUNK_MAX) ? CHUNK_MAX : (int)rem;
    bool ok = send_fs_msg(g_fs_pid, FS_WRITE, g_seq_fd, chunk, nullptr,
                          g_seq_data.data() + g_seq_offset, chunk);
    if (ok) g_seq_offset += (size_t)chunk;
    return ok;
}

bool fs_shell_try_execute(const std::vector<std::string>& a,
                          const std::string& line,
                          bool& out_waiting,
                          int& out_wait_pid) {
    if (a.empty() || !is_fs_command(a[0])) return false;

    const std::string& cmd = a[0];
    Module* fs = module_find("fs");
    if (!fs || !module_running(fs)) {
        printf("%sstart the file system first: run fs%s\n", CLR_ERR, CLR_RST);
        return true;
    }
    if (out_waiting) {
        printf("%sshell is still waiting for the previous reply%s\n", CLR_ERR, CLR_RST);
        return true;
    }

    fs_shell_abort();
    g_fs_pid = fs->pid;
    bool sent = false;

    if (cmd == "touch") {
        if (a.size() != 2) { printf("%susage: touch <file>%s\n", CLR_ERR, CLR_RST); return true; }
        if (!valid_name(a[1], "touch")) return true;
        sent = send_fs_msg(g_fs_pid, FS_CREATE, 0, 0, a[1].c_str(), nullptr);
    }
    else if (cmd == "rm") {
        if (a.size() != 2) { printf("%susage: rm <file>%s\n", CLR_ERR, CLR_RST); return true; }
        if (!valid_name(a[1], "rm")) return true;
        sent = send_fs_msg(g_fs_pid, FS_DELETE, 0, 0, a[1].c_str(), nullptr);
    }
    else if (cmd == "mv") {
        if (a.size() != 3) { printf("%susage: mv <old> <new>%s\n", CLR_ERR, CLR_RST); return true; }
        if (!valid_name(a[1], "mv") || !valid_name(a[2], "mv")) return true;
        sent = send_fs_msg(g_fs_pid, FS_RENAME, 0, 0, a[1].c_str(), a[2].c_str());
    }
    else if (cmd == "open") {
        if (a.size() != 2) { printf("%susage: open <file>%s\n", CLR_ERR, CLR_RST); return true; }
        if (!valid_name(a[1], "open")) return true;
        sent = send_fs_msg(g_fs_pid, FS_OPEN, OPEN_MODE_RDWR, 0, a[1].c_str(), nullptr);
    }
    else if (cmd == "close") {
        if (a.size() != 2) { printf("%susage: close <fd>%s\n", CLR_ERR, CLR_RST); return true; }
        char* end = nullptr;
        long fd = strtol(a[1].c_str(), &end, 10);
        if (a[1].empty() || *end != '\0' || fd < 0 || fd > INT_MAX) {
            printf("%sclose: fd must be a non-negative integer%s\n", CLR_ERR, CLR_RST);
            return true;
        }
        sent = send_fs_msg(g_fs_pid, FS_CLOSE, (int32_t)fd, 0, nullptr, nullptr);
    }
    else if (cmd == "ls") {
        if (a.size() == 1) {
            sent = send_fs_msg(g_fs_pid, FS_LIST, 0, 0, nullptr, nullptr);
        } else if (a.size() == 2 && a[1] == "-l") {
            sent = send_fs_msg(g_fs_pid, FS_LIST, 1, 0, nullptr, nullptr);
        } else {
            printf("%susage: ls [-l]%s\n", CLR_ERR, CLR_RST);
            return true;
        }
    }
    else if (cmd == "fsmap") {
        if (a.size() != 1) { printf("%susage: fsmap%s\n", CLR_ERR, CLR_RST); return true; }
        sent = send_fs_msg(g_fs_pid, FS_MAP, 0, 0, nullptr, nullptr);
    }
    else if (cmd == "fsstat") {
        if (a.size() != 1) { printf("%susage: fsstat%s\n", CLR_ERR, CLR_RST); return true; }
        sent = send_fs_msg(g_fs_pid, FS_STAT, 0, 0, nullptr, nullptr);
    }
    else if (cmd == "write") {
        if (a.size() < 3) { printf("%susage: write <file> <text>%s\n", CLR_ERR, CLR_RST); return true; }
        if (!valid_name(a[1], "write")) return true;
        size_t pos = line.find(a[1], line.find(a[0]) + a[0].size()) + a[1].size();
        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) pos++;
        g_seq_data = line.substr(pos);
        g_seq_mode = SEQ_WRITE;
        g_seq_step = 1;
        sent = send_fs_msg(g_fs_pid, FS_OPEN, OPEN_MODE_WRITE, 0, a[1].c_str(), nullptr);
    }
    else if (cmd == "cat") {
        if (a.size() != 2) { printf("%susage: cat <file>%s\n", CLR_ERR, CLR_RST); return true; }
        if (!valid_name(a[1], "cat")) return true;
        g_seq_mode = SEQ_CAT;
        g_seq_step = 1;
        sent = send_fs_msg(g_fs_pid, FS_OPEN, OPEN_MODE_READ, 0, a[1].c_str(), nullptr);
    }

    if (!sent) {
        fs_shell_abort();
        printf("%ssend failed (fs mailbox full?)%s\n", CLR_ERR, CLR_RST);
        return true;
    }

    out_waiting  = true;
    out_wait_pid = g_fs_pid;
    block_shell_for_fs();
    return true;
}

bool fs_shell_on_reply(const Message& m, bool& still_waiting) {
    if (g_seq_mode != SEQ_NONE) {
        if (m.status < 0) {
            printf("\r\x1b[K%s%s%s\n", CLR_ERR, m.payload[0] ? m.payload : "ERR: file operation failed", CLR_RST);
            if (g_seq_step == 2 && g_seq_fd >= 0) {
                g_seq_step = 3;
                if (send_fs_msg(g_fs_pid, FS_CLOSE, g_seq_fd, 0, nullptr, nullptr)) {
                    block_shell_for_fs();
                    still_waiting = true;
                } else {
                    fs_shell_abort();
                    still_waiting = false;
                }
            } else {
                fs_shell_abort();
                still_waiting = false;
            }
            return true;
        }

        if (g_seq_step == 1) {
            g_seq_fd   = m.arg1;
            g_seq_step = 2;
            bool ok = false;
            if (g_seq_mode == SEQ_WRITE) {
                ok = send_next_write_chunk();
            } else {
                ok = send_fs_msg(g_fs_pid, FS_READ, g_seq_fd, CHUNK_MAX, nullptr, nullptr);
            }
            if (!ok) {
                printf("\r\x1b[K%sERR: failed to send next FS request (mailbox full)%s\n", CLR_ERR, CLR_RST);
                fs_shell_abort();
                still_waiting = false;
                return true;
            }
            block_shell_for_fs();
            still_waiting = true;
            return false;
        }
        else if (g_seq_step == 2) {
            if (g_seq_mode == SEQ_WRITE) {
                g_seq_total += (m.arg1 > 0) ? m.arg1 : 0;
                if (g_seq_offset < g_seq_data.size()) {
                    if (!send_next_write_chunk()) {
                        printf("\r\x1b[K%sERR: failed to send next FS request (mailbox full)%s\n", CLR_ERR, CLR_RST);
                        fs_shell_abort();
                        still_waiting = false;
                        return true;
                    }
                    block_shell_for_fs();
                    still_waiting = true;
                    return false;
                }
                printf("\r\x1b[K%sOK: %d bytes written%s\n", CLR_OK, g_seq_total, CLR_RST);
            } else {
                if (m.arg1 > 0) {
                    if (g_seq_total == 0) printf("\r\x1b[K");
                    printf("%.*s", m.arg1, m.payload);
                    fflush(stdout);
                    g_seq_total += m.arg1;
                }
                if (m.arg1 == CHUNK_MAX) {
                    if (!send_fs_msg(g_fs_pid, FS_READ, g_seq_fd, CHUNK_MAX, nullptr, nullptr)) {
                        if (g_seq_total > 0) printf("\n");
                        printf("\r\x1b[K%sERR: failed to send next FS request (mailbox full)%s\n", CLR_ERR, CLR_RST);
                        fs_shell_abort();
                        still_waiting = false;
                        return true;
                    }
                    block_shell_for_fs();
                    still_waiting = true;
                    return false;
                }
                if (g_seq_total > 0) printf("\n");
                else printf("\r\x1b[K(empty file)\n");
            }
            g_seq_step = 3;
            if (!send_fs_msg(g_fs_pid, FS_CLOSE, g_seq_fd, 0, nullptr, nullptr)) {
                fs_shell_abort();
                still_waiting = false;
                return true;
            }
            block_shell_for_fs();
            still_waiting = true;
            return true;
        }
        else if (g_seq_step == 3) {
            fs_shell_abort();
            still_waiting = false;
            return false;
        }
    }

    if (m.status >= 0 && m.payload[0] == '\0') {
        if (m.arg2 == 0) still_waiting = false;
        return false;
    }

    print_fs_reply(m);
    if (m.arg2 == 0) still_waiting = false;
    return true;
}