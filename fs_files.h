// fs_files.h - Open-file table and file descriptor layer on top of fs_core.
#pragma once
#include "fs_core.h"

const int FS_MAX_OPEN = 16;

enum {
    FS_MODE_RDWR   = 0,
    FS_MODE_READ   = 1,
    FS_MODE_WRITE  = 2,
    FS_MODE_APPEND = 3
};

struct OpenFile {
    bool in_use;
    int  dir_idx;
    int  mode;
    int  offset;
};

void fs_files_reset();
int  fs_open(const char* name, int mode);
int  fs_close(int fd);
int  fs_read(int fd, char* buf, int max);
int  fs_write(int fd, const char* data, int len);
int  fs_open_count();
bool fs_is_open(int dir_idx);
