// fs_core.h - RAM-disk storage: data blocks, free-block bitmap, FAT, directory.
// Pure data structures. No IPC in this file.
#pragma once

enum { FS_OK = 0, ERR_NOTFOUND = -1, ERR_EXISTS = -2, ERR_NOSPACE = -3,
       ERR_BADFD = -4, ERR_DIRFULL = -5, ERR_BUSY = -6, ERR_NAME = -7 };

const int FS_BLOCK_SIZE = 64;
const int FS_NUM_BLOCKS = 128;
const int FS_MAX_FILES  = 32;
const int FS_MAX_NAME   = 16;

struct DirEntry {
    bool in_use;
    char name[FS_MAX_NAME];
    int  size;          // file size in bytes
    int  first_block;   // first block of the chain, -1 if the file is empty
};

void fs_format();                                    // wipe the whole RAM-disk
int  fs_create(const char* name);                    // FS_OK / ERR_EXISTS / ERR_DIRFULL / ERR_NAME
int  fs_delete(const char* name);                    // frees the whole block chain
int  fs_rename(const char* oldn, const char* newn);  // FS_OK / ERR_NOTFOUND / ERR_EXISTS / ERR_NAME
int  fs_truncate(int dir_idx);                       // free block chain and reset size to 0
int  fs_find(const char* name);                      // directory index, or ERR_NOTFOUND
int  fs_read_at(int dir_idx, int offset, char* buf, int max);         // bytes read
int  fs_write_at(int dir_idx, int offset, const char* data, int len); // bytes written / ERR_NOSPACE
const DirEntry* fs_dir_entry(int index);             // 0..FS_MAX_FILES-1, for ls (nullptr if out of range)
void fs_stats(int* files, int* used_blocks, int* total_blocks);
char fs_block_state(int block);                      // '.' free, '#' used, for fsmap
