#include "kernel.h"
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include "mem.h"
#include "ipc.h"

uint32_t g_ticks = 0;
bool     g_paused = false;
int      g_steps_left = 0;
CPU      g_cpus[NUM_CPUS];

static PCB  g_procs[MAX_PROCS];
static int  g_next_pid = 1;

const char* state_name(ProcState s) {
    switch (s) {
        case P_NEW:     return "NEW";
        case P_READY:   return "READY";
        case P_RUNNING: return "RUNNING";
        case P_BLOCKED: return "BLOCKED";
        case P_EXIT:    return "EXIT";
    }
    return "?";
}

// ============================================================ trace log
struct TraceEntry { uint32_t tick; char text[TRACE_TEXT]; };
static TraceEntry g_trace[TRACE_SIZE];
static int  g_trace_head = 0;      // next slot to write
static int  g_trace_count = 0;     // how many valid entries (max TRACE_SIZE)
static bool g_trace_on = true;

void trace_enable(bool on) { g_trace_on = on; }
bool trace_enabled() { return g_trace_on; }

void trace_log(const char* fmt, ...) {
    if (!g_trace_on) return;
    TraceEntry& e = g_trace[g_trace_head];
    e.tick = g_ticks;
    va_list ap; va_start(ap, fmt);
    vsnprintf(e.text, TRACE_TEXT, fmt, ap);
    va_end(ap);
    g_trace_head = (g_trace_head + 1) % TRACE_SIZE;     // wrap around: oldest is overwritten
    if (g_trace_count < TRACE_SIZE) g_trace_count++;
}

void trace_dump(int n) {
    if (n > g_trace_count) n = g_trace_count;
    if (n <= 0) { printf("(trace is empty)\n"); return; }
    int start = (g_trace_head - n + TRACE_SIZE) % TRACE_SIZE;
    for (int i = 0; i < n; i++) {
        const TraceEntry& e = g_trace[(start + i) % TRACE_SIZE];
        printf("[%6u] %s\n", e.tick, e.text);
    }
}

// ============================================================ ready queue (FIFO)
static int g_rq[MAX_PROCS];
static int g_rq_head = 0, g_rq_count = 0;

static void rq_push(int pid) {
    g_rq[(g_rq_head + g_rq_count) % MAX_PROCS] = pid;
    g_rq_count++;
}
static int rq_pop() {
    if (g_rq_count == 0) return -1;
    int pid = g_rq[g_rq_head];
    g_rq_head = (g_rq_head + 1) % MAX_PROCS;
    g_rq_count--;
    return pid;
}
static void rq_remove(int pid) {            // used by kill
    int keep[MAX_PROCS], k = 0;
    while (g_rq_count > 0) { int p = rq_pop(); if (p != pid) keep[k++] = p; }
    for (int i = 0; i < k; i++) rq_push(keep[i]);
}

// Copies the ready queue into out[] (front of the queue first), for `top`. Returns how many.
int rq_snapshot(int* out, int max) {
    int n = (g_rq_count < max) ? g_rq_count : max;
    for (int i = 0; i < n; i++) out[i] = g_rq[(g_rq_head + i) % MAX_PROCS];
    return n;
}

// One display character per PID: '.' = none, 1-9, then A-Z (wraps). Used by mem and gantt.
char pid_char(int pid) {
    if (pid <= 0) return '.';
    if (pid < 10) return (char)('0' + pid);
    return (char)('A' + (pid - 10) % 26);
}

// ============================================================ Gantt history
// g_gantt[c][t % GANTT_LEN] = PID that ran on CPU c during tick t (0 = idle).
static int g_gantt[NUM_CPUS][GANTT_LEN];

void gantt_print(int n) {
    if (n > GANTT_LEN) n = GANTT_LEN;
    if (n > (int)g_ticks) n = (int)g_ticks;
    if (n <= 0) { printf("(no ticks yet)\n"); return; }
    uint32_t first = g_ticks - (uint32_t)n + 1;
    printf("Gantt chart, ticks %u..%u (1 column = 1 tick, '.' = idle, '|' = every 10th tick)\n",
           first, g_ticks);

    // Tick-number ruler aligned with the 6-char "CPU%d  " prefix and '|' marks below
    char ruler[GANTT_LEN + 16];
    memset(ruler, ' ', sizeof(ruler));
    int ruler_len = 0;
    int next_free = 0;
    for (uint32_t t = first; t <= g_ticks; t++) {
        if (t % 10 != 0) continue;
        int col = (int)(t - first);
        if (col < next_free) continue;
        char num[16];
        int len = snprintf(num, sizeof(num), "%u", t);
        if (len > 0 && len < (int)sizeof(num) && col + len < (int)sizeof(ruler)) {
            memcpy(ruler + col, num, (size_t)len);
            if (col + len > ruler_len) ruler_len = col + len;
            next_free = col + len + 1;
        }
    }
    ruler[ruler_len] = '\0';
    if (ruler_len > 0) printf("      %s\n", ruler);

    printf("      ");
    for (uint32_t t = first; t <= g_ticks; t++) putchar(t % 10 == 0 ? '|' : ' ');
    printf("\n");

    int seen[32], nseen = 0;                             // distinct PIDs shown (for the legend)
    for (int c = 0; c < NUM_CPUS; c++) {
        printf("CPU%d  ", c);
        for (uint32_t t = first; t <= g_ticks; t++) {
            int pid = g_gantt[c][t % GANTT_LEN];
            putchar(pid_char(pid));
            bool known = (pid == 0);
            for (int i = 0; i < nseen && !known; i++) known = (seen[i] == pid);
            if (!known && nseen < 32) seen[nseen++] = pid;
        }
        printf("\n");
    }

    if (nseen == 0) {
        printf("Legend: (all idle)\n");
    } else {
        printf("Legend:");
        for (int i = 0; i < nseen; i++) {
            PCB* p = proc_find(seen[i]);
            printf(" %c=%s(PID %d)", pid_char(seen[i]), p ? p->name : "?", seen[i]);
        }
        printf("\n");
    }
}

// ============================================================ process table
PCB* proc_table() { return g_procs; }

PCB* proc_find(int pid) {
    for (int i = 0; i < MAX_PROCS; i++)
        if (g_procs[i].in_use && g_procs[i].pid == pid) return &g_procs[i];
    return nullptr;
}

int proc_create(const char* name, int burst, int mem_blocks, TaskStep step, const char* entry_name) {
    int slot = -1;
    for (int i = 0; i < MAX_PROCS && slot < 0; i++)
        if (!g_procs[i].in_use) slot = i;
    for (int i = 0; i < MAX_PROCS && slot < 0; i++)      // table full: recycle a finished process
        if (g_procs[i].state == P_EXIT) slot = i;
    if (slot < 0) return -1;

    int pid = g_next_pid;
    if (mem_alloc(pid, mem_blocks) < 0) return -2;       // all-or-nothing memory request
    g_next_pid++;

    PCB& p = g_procs[slot];
    memset(&p, 0, sizeof(p));
    p.in_use = true;
    p.pid = pid;
    strncpy(p.name, name, MAX_NAME - 1);
    p.state = P_NEW;
    p.burst_left = burst;
    p.cpu = -1;
    p.created_tick = g_ticks;
    p.entry_name = entry_name;
    p.step = step;
    p.mem_blocks = mem_blocks;
    p.script_id = -1;                                    // not a scripted workload (workload.cpp sets it)
    ipc_reset(&p);                                       // empty mailbox
    trace_log("PID %d (%s) created: NEW, %d block(s)", p.pid, p.name, mem_blocks);

    p.state = P_READY;                                   // admitted immediately
    rq_push(p.pid);
    trace_log("PID %d (%s) NEW -> READY", p.pid, p.name);
    return p.pid;
}

bool proc_kill(int pid) {
    PCB* p = proc_find(pid);
    if (!p || p->state == P_EXIT) return false;
    if (p->state == P_READY) rq_remove(pid);
    if (p->cpu >= 0) { g_cpus[p->cpu].current_pid = -1; p->cpu = -1; }
    trace_log("PID %d (%s) %s -> EXIT (killed)", p->pid, p->name, state_name(p->state));
    p->state = P_EXIT;
    p->waiting_for[0] = '\0';
    mem_free_all(p->pid);
    return true;
}

// ---- blocking / waking: the heart of BLOCKED state ----
void proc_block(PCB* p, const char* waiting_for) {
    if (p->state == P_EXIT || p->state == P_BLOCKED) return;
    if (p->state == P_READY) rq_remove(p->pid);
    if (p->cpu >= 0) { g_cpus[p->cpu].current_pid = -1; p->cpu = -1; }   // give up the CPU
    trace_log("PID %d (%s) %s -> BLOCKED (waiting for %s)", p->pid, p->name,
              state_name(p->state), waiting_for);
    p->state = P_BLOCKED;
    strncpy(p->waiting_for, waiting_for, sizeof(p->waiting_for) - 1);
    p->waiting_for[sizeof(p->waiting_for) - 1] = '\0';
}

void proc_wake(PCB* p, const char* reason) {
    if (p->state != P_BLOCKED) return;
    trace_log("PID %d (%s) BLOCKED -> READY (%s)", p->pid, p->name, reason);
    p->state = P_READY;
    p->waiting_for[0] = '\0';
    rq_push(p->pid);
}

// ============================================================ scheduler (Round Robin)
static void schedule_cpu(int c) {
    CPU& cpu = g_cpus[c];
    cpu.total_ticks++;
    int& gantt_slot = g_gantt[c][g_ticks % GANTT_LEN];
    gantt_slot = 0;                                    // idle unless a process runs below

    // 1. idle CPU: dispatch the next READY process
    if (cpu.current_pid < 0) {
        int pid = rq_pop();
        if (pid < 0) return;                           // nothing to run: CPU stays idle
        PCB* p = proc_find(pid);
        p->state = P_RUNNING;
        p->cpu = c;
        p->quantum_left = TIME_QUANTUM;
        cpu.current_pid = pid;
        trace_log("CPU%d dispatch PID %d (%s): READY -> RUNNING", c, pid, p->name);
    }

    // 2. run the current process for one tick
    PCB* p = proc_find(cpu.current_pid);
    p->cpu_ticks++;
    cpu.busy_ticks++;
    gantt_slot = p->pid;                               // record it for the Gantt chart
    if (p->burst_left > 0) p->burst_left--;
    p->quantum_left--;
    if (p->step) p->step(*p);                          // run the task for this tick
    if (p->state != P_RUNNING) return;                 // it blocked (or was killed) during its step

    // 3. what happened this tick?
    if (p->burst_left == 0) {                          // finished its work
        trace_log("PID %d (%s) RUNNING -> EXIT (done, %u ticks)", p->pid, p->name, p->cpu_ticks);
        p->state = P_EXIT;
        p->cpu = -1;
        cpu.current_pid = -1;
        mem_free_all(p->pid);
    } else if (p->quantum_left == 0) {                 // time slice used up
        if (g_rq_count > 0) {                          // someone else is waiting: preempt
            trace_log("CPU%d quantum expired: PID %d (%s) RUNNING -> READY", c, p->pid, p->name);
            p->state = P_READY;
            p->cpu = -1;
            cpu.current_pid = -1;
            rq_push(p->pid);
        } else {
            p->quantum_left = TIME_QUANTUM;            // nobody waiting: keep running
        }
    }
}

void kernel_init(TaskStep shell_step) {
    memset(g_procs, 0, sizeof(g_procs));
    memset(g_gantt, 0, sizeof(g_gantt));
    for (int c = 0; c < NUM_CPUS; c++) g_cpus[c] = {-1, 0, 0};
    mem_init();
    // PID 1: the shell task, never exits. With shell_step it sleeps (BLOCKED) between commands.
    proc_create("shell", -1, 1, shell_step, "shell_step");
}

// One call = one real tick period. Honors pause / step.
void kernel_clock() {
    if (g_paused && g_steps_left == 0) return;         // frozen
    g_ticks++;
    for (int c = 0; c < NUM_CPUS; c++) schedule_cpu(c);   // every CPU updated in turn
    if (g_paused && g_steps_left > 0) g_steps_left--;
}
