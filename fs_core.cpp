// fs_core.cpp - RAM-disk with linked allocation (FAT-style next-block table).
//
// A file is a chain of blocks:  first_block -> next[first_block] -> ... -> -1 (end).
// Four tables make up the disk:
//   g_blocks : the actual bytes (128 blocks x 64 bytes)
//   g_used   : free-block bitmap (true = block is taken)
//   g_next   : the FAT, next[b] = next block of the same file, or -1 at the end
//   g_dir    : directory (name, size, first_block)
#include <cstring>
#include "fs_core.h"

static char     g_blocks[FS_NUM_BLOCKS][FS_BLOCK_SIZE];
static bool     g_used[FS_NUM_BLOCKS];
static int      g_next[FS_NUM_BLOCKS];
static DirEntry g_dir[FS_MAX_FILES];

// ---------- private helpers ----------

// Is this a legal file name? Not empty, shorter than FS_MAX_NAME, printable ASCII, no spaces.
static bool name_ok(const char* name) {
    if (name == nullptr) return false;
    int len = (int)strlen(name);
    if (len == 0 || len >= FS_MAX_NAME) return false;
    for (int i = 0; i < len; i++) {
        if (name[i] <= ' ' || name[i] > '~') return false;
    }
    return true;
}

// Take the lowest free block: mark it used, clear its data, make it the end of a chain.
// Returns the block number, or -1 if the disk is full.
static int alloc_block() {
    for (int b = 0; b < FS_NUM_BLOCKS; b++) {
        if (!g_used[b]) {
            g_used[b] = true;
            g_next[b] = -1;
            memset(g_blocks[b], 0, FS_BLOCK_SIZE);
            return b;
        }
    }
    return -1;
}

// Free every block of a chain, starting at 'first' (does nothing if first == -1).
static void free_chain(int first) {
    int b = first;
    while (b != -1) {
        int nxt = g_next[b];
        g_used[b] = false;
        g_next[b] = -1;
        b = nxt;
    }
}

// ---------- public functions ----------

// Wipe everything: all blocks free, FAT cleared, directory empty.
void fs_format() {
    memset(g_blocks, 0, sizeof(g_blocks));
    memset(g_dir, 0, sizeof(g_dir));
    for (int b = 0; b < FS_NUM_BLOCKS; b++) {
        g_used[b] = false;
        g_next[b] = -1;
    }
    for (int i = 0; i < FS_MAX_FILES; i++) g_dir[i].first_block = -1;
}

// Look up a name. Returns the directory index, or ERR_NOTFOUND.
int fs_find(const char* name) {
    if (name == nullptr) return ERR_NOTFOUND;
    for (int i = 0; i < FS_MAX_FILES; i++) {
        if (g_dir[i].in_use && strcmp(g_dir[i].name, name) == 0) return i;
    }
    return ERR_NOTFOUND;
}

// Make an empty file (size 0, no blocks yet; the first write allocates block 1).
int fs_create(const char* name) {
    if (!name_ok(name)) return ERR_NAME;
    if (fs_find(name) >= 0) return ERR_EXISTS;
    for (int i = 0; i < FS_MAX_FILES; i++) {
        if (!g_dir[i].in_use) {
            g_dir[i].in_use = true;
            strcpy(g_dir[i].name, name);   // safe: name_ok() guarantees it fits
            g_dir[i].size = 0;
            g_dir[i].first_block = -1;
            return FS_OK;
        }
    }
    return ERR_DIRFULL;
}

// Remove a file: free its whole block chain, then clear its directory slot.
int fs_delete(const char* name) {
    int idx = fs_find(name);
    if (idx < 0) return ERR_NOTFOUND;
    free_chain(g_dir[idx].first_block);
    memset(&g_dir[idx], 0, sizeof(DirEntry));
    g_dir[idx].first_block = -1;
    return FS_OK;
}

// Rename = change only the name in the directory entry. Blocks and FAT stay the same.
int fs_rename(const char* oldn, const char* newn) {
    int idx = fs_find(oldn);
    if (idx < 0) return ERR_NOTFOUND;
    if (!name_ok(newn)) return ERR_NAME;
    if (fs_find(newn) >= 0) return ERR_EXISTS;
    strcpy(g_dir[idx].name, newn);
    return FS_OK;
}

// Truncate = free the file's block chain and reset its size to 0.
int fs_truncate(int dir_idx) {
    if (dir_idx < 0 || dir_idx >= FS_MAX_FILES || !g_dir[dir_idx].in_use) return ERR_NOTFOUND;
    free_chain(g_dir[dir_idx].first_block);
    g_dir[dir_idx].first_block = -1;
    g_dir[dir_idx].size = 0;
    return FS_OK;
}

// Read up to 'max' bytes starting at byte 'offset'. Returns bytes read (0 at/after end of file).
int fs_read_at(int dir_idx, int offset, char* buf, int max) {
    if (dir_idx < 0 || dir_idx >= FS_MAX_FILES || !g_dir[dir_idx].in_use) return ERR_NOTFOUND;
    DirEntry& e = g_dir[dir_idx];
    if (offset < 0 || offset >= e.size || max <= 0) return 0;

    int count = e.size - offset;          // bytes left in the file
    if (count > max) count = max;

    int cur = e.first_block;
    for (int i = 0; i < offset / FS_BLOCK_SIZE; i++) cur = g_next[cur];   // skip whole blocks

    int pos = offset % FS_BLOCK_SIZE;     // position inside the current block
    for (int n = 0; n < count; n++) {
        if (pos == FS_BLOCK_SIZE) {       // finished this block: follow the chain
            cur = g_next[cur];
            pos = 0;
        }
        buf[n] = g_blocks[cur][pos++];
    }
    return count;
}

// Write 'len' bytes at byte 'offset' (offset must be 0..size, no gaps).
// Allocates new blocks and links them into the chain when the file grows.
// Returns bytes written, or ERR_NOSPACE if nothing could be written because the disk is full.
int fs_write_at(int dir_idx, int offset, const char* data, int len) {
    if (dir_idx < 0 || dir_idx >= FS_MAX_FILES || !g_dir[dir_idx].in_use) return ERR_NOTFOUND;
    DirEntry& e = g_dir[dir_idx];
    if (data == nullptr || len <= 0 || offset < 0 || offset > e.size) return 0;

    // 1. Walk to the block that holds 'offset', allocating missing blocks on the way.
    int target = offset / FS_BLOCK_SIZE;
    int cur = e.first_block;
    int prev = -1;
    for (int i = 0; i <= target; i++) {
        if (cur == -1) {                          // chain ended: add a block
            int nb = alloc_block();
            if (nb < 0) return ERR_NOSPACE;
            if (prev == -1) e.first_block = nb;   // file was empty
            else g_next[prev] = nb;               // link onto the old last block
            cur = nb;
        }
        if (i < target) {
            prev = cur;
            cur = g_next[cur];
        }
    }

    // 2. Copy bytes, moving to (or allocating) the next block whenever one fills up.
    int pos = offset % FS_BLOCK_SIZE;
    int written = 0;
    while (written < len) {
        if (pos == FS_BLOCK_SIZE) {
            int nb = g_next[cur];
            if (nb == -1) {
                nb = alloc_block();
                if (nb < 0) break;                // disk full: keep what we already wrote
                g_next[cur] = nb;
            }
            cur = nb;
            pos = 0;
        }
        g_blocks[cur][pos++] = data[written++];
    }

    if (offset + written > e.size) e.size = offset + written;
    return written;
}

// Directory entry by index (for ls). nullptr if the index is out of range.
const DirEntry* fs_dir_entry(int index) {
    if (index < 0 || index >= FS_MAX_FILES) return nullptr;
    return &g_dir[index];
}

// Number of files, used blocks, total blocks.
void fs_stats(int* files, int* used_blocks, int* total_blocks) {
    int f = 0, u = 0;
    for (int i = 0; i < FS_MAX_FILES; i++) if (g_dir[i].in_use) f++;
    for (int b = 0; b < FS_NUM_BLOCKS; b++) if (g_used[b]) u++;
    if (files) *files = f;
    if (used_blocks) *used_blocks = u;
    if (total_blocks) *total_blocks = FS_NUM_BLOCKS;
}

// One character for fsmap: '#' used, '.' free ('?' if the block number is invalid).
char fs_block_state(int block) {
    if (block < 0 || block >= FS_NUM_BLOCKS) return '?';
    return g_used[block] ? '#' : '.';
}
