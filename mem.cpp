#include "mem.h"
#include "kernel.h"
#include "config.h"
#include <cstdio>

// g_owner[b] = PID that owns block b, or 0 when the block is free.
static int g_owner[MEM_BLOCKS];

void mem_init() {
    for (int b = 0; b < MEM_BLOCKS; b++) g_owner[b] = 0;
}

int mem_total() { return MEM_BLOCKS; }
int mem_used() {
    int n = 0;
    for (int b = 0; b < MEM_BLOCKS; b++) if (g_owner[b]) n++;
    return n;
}
int mem_free() { return MEM_BLOCKS - mem_used(); }

int mem_alloc(int pid, int nblocks) {
    if (nblocks < 0 || nblocks > mem_free()) {
        trace_log("MEM alloc PID %d: %d block(s) FAILED (%d free)", pid, nblocks, mem_free());
        return -1;
    }
    int given = 0;
    for (int b = 0; b < MEM_BLOCKS && given < nblocks; b++)     // first free blocks found
        if (g_owner[b] == 0) { g_owner[b] = pid; given++; }
    PCB* p = proc_find(pid);
    if (p) p->mem_blocks += nblocks;                             // (new PCBs are set by proc_create)
    trace_log("MEM alloc PID %d: %d block(s), %d free", pid, nblocks, mem_free());
    return 0;
}

void mem_free_all(int pid) {
    int freed = 0;
    for (int b = 0; b < MEM_BLOCKS; b++)
        if (g_owner[b] == pid) { g_owner[b] = 0; freed++; }
    PCB* p = proc_find(pid);
    if (p) p->mem_blocks = 0;
    if (freed) trace_log("MEM free PID %d: %d block(s), %d free", pid, freed, mem_free());
}

static char owner_char(int pid) {
    if (pid == 0) return '.';
    if (pid < 10) return (char)('0' + pid);
    return (char)('A' + (pid - 10) % 26);
}

void mem_print() {
    printf("Memory: %d blocks x %d B = %d B | used %d | free %d\n",
           MEM_BLOCKS, MEM_BLOCK_SIZE, MEM_BLOCKS * MEM_BLOCK_SIZE, mem_used(), mem_free());
    printf("Block map ('.' free, digit/letter = owner PID):\n");
    const int ROW = 32;
    for (int r = 0; r < MEM_BLOCKS; r += ROW) {
        int end = (r + ROW < MEM_BLOCKS) ? r + ROW : MEM_BLOCKS;
        printf(" %3d-%-3d [", r, end - 1);
        for (int b = r; b < end; b++) putchar(owner_char(g_owner[b]));
        printf("]\n");
    }
    printf("Owners:\n");
    PCB* t = proc_table();
    for (int i = 0; i < MAX_PROCS; i++)
        if (t[i].in_use && t[i].mem_blocks > 0)
            printf("  PID %-3d %-*s %2d block(s)  map char '%c'\n", t[i].pid, MAX_NAME, t[i].name,
                   t[i].mem_blocks, owner_char(t[i].pid));
}
