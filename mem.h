// mem.h - basic memory manager: a pool of MEM_BLOCKS fixed-size blocks.
// A process asks for n blocks when it is created; they are returned when it exits or is killed.
#pragma once

void mem_init();
int  mem_alloc(int pid, int nblocks);   // 0 = ok, -1 = not enough free blocks (nothing allocated)
void mem_free_all(int pid);             // give back every block this PID holds
int  mem_total();
int  mem_used();
int  mem_free();
void mem_print();                       // the `mem` command: totals, block map, owners
