// kernel.h - Solus microkernel: timer, process table (PCB), Round Robin scheduler, trace log,
//            blocking / waking (used by IPC).
#pragma once
#include <cstdint>
#include "config.h"

enum ProcState { P_NEW, P_READY, P_RUNNING, P_BLOCKED, P_EXIT };
const char* state_name(ProcState s);

struct PCB;
typedef void (*TaskStep)(PCB& self);   // a task = a function called once per tick it runs

struct PCB {
    bool      in_use;
    int       pid;
    char      name[MAX_NAME];
    ProcState state;
    char      waiting_for[24];   // what a BLOCKED process waits for ("" otherwise)
    uint32_t  cpu_ticks;         // CPU ticks used so far
    int       burst_left;        // ticks of work left; -1 = runs until killed (shell, modules)
    int       quantum_left;      // remaining ticks in the current Round Robin slice
    int       cpu;               // virtual CPU it is running on, -1 if none
    uint32_t  created_tick;
    const char* entry_name;      // name of the task's step function (shown by ps <pid>)
    TaskStep  step;              // called each tick the task runs (nullptr = plain workload)
    int       mem_blocks;        // blocks held (kept up to date by the memory manager)
    int       mailbox_len;       // messages waiting (kept up to date by IPC)
    char      metrics[METRICS_TEXT];   // module's line for `top` (set through KERN_METRICS)
};

struct CPU {
    int      current_pid;        // -1 = idle
    uint32_t busy_ticks;
    uint32_t total_ticks;
};

// ---- global kernel state ----
extern uint32_t g_ticks;
extern bool     g_paused;
extern int      g_steps_left;
extern CPU      g_cpus[NUM_CPUS];

// ---- kernel API ----
void kernel_init();
void kernel_clock();                                   // one call = one real tick period
// returns PID; -1 = process table full; -2 = not enough memory blocks
int  proc_create(const char* name, int burst, int mem_blocks = 1,
                 TaskStep step = nullptr, const char* entry_name = "workload_step");
bool proc_kill(int pid);
PCB* proc_find(int pid);
PCB* proc_table();
void proc_block(PCB* p, const char* waiting_for);      // RUNNING/READY -> BLOCKED
void proc_wake(PCB* p);                                // BLOCKED -> READY

// ---- trace log (fixed-size circular buffer) ----
void trace_log(const char* fmt, ...);
void trace_enable(bool on);
bool trace_enabled();
void trace_dump(int n);
