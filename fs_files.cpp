// fs_files.cpp - Open-file table implementation on top of fs_core.
#include <cstring>
#include "fs_files.h"

static OpenFile g_open[FS_MAX_OPEN];

// ---------- Private Helpers ----------

static OpenFile* slot_for(int fd) {
    if (fd < 0 || fd >= FS_MAX_OPEN) return nullptr;
    if (!g_open[fd].in_use) return nullptr;
    return &g_open[fd];
}

static bool can_read(int mode)  { return mode == FS_MODE_RDWR || mode == FS_MODE_READ; }
static bool can_write(int mode) { return mode != FS_MODE_READ; }

// ---------- Open-File Table API ----------

void fs_files_reset() {
    memset(g_open, 0, sizeof(g_open));
    for (int i = 0; i < FS_MAX_OPEN; i++) g_open[i].dir_idx = -1;
}

int fs_open(const char* name, int mode) {
    if (mode < FS_MODE_RDWR || mode > FS_MODE_APPEND) return ERR_BADFD;
    int idx = fs_find(name);
    if (idx < 0) return ERR_NOTFOUND;
    if (mode == FS_MODE_WRITE && fs_is_open(idx)) return ERR_BUSY;

    for (int fd = 0; fd < FS_MAX_OPEN; fd++) {
        if (!g_open[fd].in_use) {
            if (mode == FS_MODE_WRITE) fs_truncate(idx);
            g_open[fd].in_use  = true;
            g_open[fd].dir_idx = idx;
            g_open[fd].mode    = mode;
            g_open[fd].offset  = 0;
            if (mode == FS_MODE_APPEND) {
                const DirEntry* e = fs_dir_entry(idx);
                g_open[fd].offset = e ? e->size : 0;
            }
            return fd;
        }
    }
    return ERR_BUSY;
}

int fs_close(int fd) {
    OpenFile* f = slot_for(fd);
    if (!f) return ERR_BADFD;
    f->in_use  = false;
    f->dir_idx = -1;
    f->mode    = 0;
    f->offset  = 0;
    return FS_OK;
}

int fs_read(int fd, char* buf, int max) {
    OpenFile* f = slot_for(fd);
    if (!f || !can_read(f->mode)) return ERR_BADFD;
    if (buf == nullptr || max <= 0) return 0;
    int n = fs_read_at(f->dir_idx, f->offset, buf, max);
    if (n > 0) f->offset += n;
    return n;
}

int fs_write(int fd, const char* data, int len) {
    OpenFile* f = slot_for(fd);
    if (!f || !can_write(f->mode)) return ERR_BADFD;
    if (data == nullptr || len <= 0) return 0;
    int n = fs_write_at(f->dir_idx, f->offset, data, len);
    if (n > 0) f->offset += n;
    return n;
}

int fs_open_count() {
    int c = 0;
    for (int i = 0; i < FS_MAX_OPEN; i++) if (g_open[i].in_use) c++;
    return c;
}

bool fs_is_open(int dir_idx) {
    if (dir_idx < 0) return false;
    for (int i = 0; i < FS_MAX_OPEN; i++)
        if (g_open[i].in_use && g_open[i].dir_idx == dir_idx) return true;
    return false;
}
