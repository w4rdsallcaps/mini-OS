// kernel.h - Solus microkernel: timer, process table (PCB), Round Robin scheduler, trace log.
#pragma once
#include <cstdint>
#include "config.h"

enum ProcState { P_NEW, P_READY, P_RUNNING, P_BLOCKED, P_EXIT };
const char* state_name(ProcState s);

struct PCB {
    bool      in_use;
    int       pid;
    char      name[MAX_NAME];
    ProcState state;
    char      waiting_for[24];   // what a BLOCKED process waits for ("" otherwise)
    uint32_t  cpu_ticks;         // CPU ticks used so far
    int       burst_left;        // ticks of work left; -1 = runs forever (the shell)
    int       quantum_left;      // remaining ticks in the current Round Robin slice
    int       cpu;               // virtual CPU it is running on, -1 if none
    uint32_t  created_tick;
    const char* entry_name;      // name of the task's step function (shown by ps <pid>)
    int       mem_blocks;        // TODO: filled in by the memory manager
    int       mailbox_len;       // TODO: filled in by the IPC mailboxes
};

struct CPU {
    int      current_pid;        // -1 = idle
    uint32_t busy_ticks;
    uint32_t total_ticks;
};

// ---- global kernel state (read by the shell for time / top) ----
extern uint32_t g_ticks;
extern bool     g_paused;
extern int      g_steps_left;
extern CPU      g_cpus[NUM_CPUS];

// ---- kernel API ----
void kernel_init();
void kernel_clock();                         // called once per real tick period by main()
int  proc_create(const char* name, int burst);   // returns PID, or -1 if the table is full
bool proc_kill(int pid);
PCB* proc_find(int pid);
PCB* proc_table();                           // the whole table (MAX_PROCS entries)

// ---- trace log (fixed-size circular buffer) ----
void trace_log(const char* fmt, ...);
void trace_enable(bool on);
bool trace_enabled();
void trace_dump(int n);                      // print the last n events, oldest first
