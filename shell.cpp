#include "shell.h"
#include "kernel.h"
#include "config.h"
#include "mem.h"
#include "ipc.h"
#include "module.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <sstream>

static std::string g_line;
static bool g_quit = false;
static bool g_waiting = false;      // shell is BLOCKED, waiting for a module's reply
static int  g_wait_pid = 0;

bool shell_should_quit() { return g_quit; }
static void prompt() { printf("solus> "); fflush(stdout); }

// ------------------------------------------------------------ helpers
static void bar(int pct) {                       // [####......] 40%
    int filled = pct / 10;
    printf("[");
    for (int i = 0; i < 10; i++) putchar(i < filled ? '#' : '.');
    printf("] %3d%%", pct);
}

// ------------------------------------------------------------ commands
static void cmd_help() {
    printf("General  : help, clear, time, exit\n"
           "Processes: ps, ps <pid>, top, spawn <name> [burst] [blocks], kill <pid>\n"
           "Memory   : mem\n"
           "Debug    : trace [n], trace on|off, pause, step [n], resume\n"
           "Module   : run <module>   (run alone lists modules)\n");
    for (int i = 0; i < module_count(); i++) {
        Module* m = module_at(i);
        printf("  module %-8s commands:", m->name);
        for (int c = 0; m->commands && m->commands[c]; c++) printf(" %s", m->commands[c]);
        printf("\n");
    }
}

static void cmd_time() {
    printf("uptime: %u ticks (%.1f s)   [TICK_RATE_HZ = %d]\n",
           g_ticks, (double)g_ticks / TICK_RATE_HZ, TICK_RATE_HZ);
}

static void cmd_ps_all() {
    printf("%-4s %-*s %-8s %-10s %s\n", "PID", MAX_NAME, "NAME", "STATE", "CPU_TICKS", "WAITING_FOR");
    PCB* t = proc_table();
    for (int i = 0; i < MAX_PROCS; i++)
        if (t[i].in_use)
            printf("%-4d %-*s %-8s %-10u %s\n", t[i].pid, MAX_NAME, t[i].name,
                   state_name(t[i].state), t[i].cpu_ticks, t[i].waiting_for);
}

static void cmd_ps_one(int pid) {
    PCB* p = proc_find(pid);
    if (!p) { printf("ps: no such PID %d\n", pid); return; }
    printf("PID          : %d\n", p->pid);
    printf("Name         : %s\n", p->name);
    printf("State        : %s\n", state_name(p->state));
    printf("Waiting for  : %s\n", p->waiting_for[0] ? p->waiting_for : "-");
    printf("Entry point  : %s\n", p->entry_name);
    printf("CPU          : %d\n", p->cpu);
    printf("CPU ticks    : %u\n", p->cpu_ticks);
    printf("Burst left   : %d%s\n", p->burst_left, p->burst_left < 0 ? " (runs forever)" : "");
    printf("Created at   : tick %u\n", p->created_tick);
    printf("Mailbox len  : %d\n", p->mailbox_len);
    printf("Memory held  : %d block(s)\n", p->mem_blocks);
}

static void cmd_top() {
    printf("== Solus top | tick %u (%.1f s) | %d CPUs%s ==\n", g_ticks,
           (double)g_ticks / TICK_RATE_HZ, NUM_CPUS, g_paused ? " | PAUSED" : "");
    printf("-- Processes --\n");
    cmd_ps_all();
    printf("-- CPUs --\n");
    for (int c = 0; c < NUM_CPUS; c++) {
        int pct = g_cpus[c].total_ticks ? (int)(100u * g_cpus[c].busy_ticks / g_cpus[c].total_ticks) : 0;
        printf("CPU%d ", c);
        bar(pct);
        if (g_cpus[c].current_pid >= 0) printf("  running PID %d", g_cpus[c].current_pid);
        else printf("  idle");
        printf("\n");
    }
    printf("-- Memory --\n");
    printf("Total %d | Used %d | Free %d blocks  ", mem_total(), mem_used(), mem_free());
    bar(100 * mem_used() / mem_total());
    printf("\n-- Module --\n");
    bool any = false;
    PCB* t = proc_table();
    for (int i = 0; i < MAX_PROCS; i++)
        if (t[i].in_use && t[i].state != P_EXIT && t[i].metrics[0]) {
            printf("PID %d %s: %s\n", t[i].pid, t[i].name, t[i].metrics);
            any = true;
        }
    if (!any) printf("(no module running)\n");
}

static void execute(const std::string& line) {
    std::istringstream iss(line);
    std::vector<std::string> a;
    std::string w;
    while (iss >> w) a.push_back(w);
    if (a.empty()) return;
    const std::string& cmd = a[0];

    if (cmd == "help") cmd_help();
    else if (cmd == "clear") printf("\x1b[2J\x1b[H");
    else if (cmd == "time") cmd_time();
    else if (cmd == "exit" || cmd == "quit") g_quit = true;
    else if (cmd == "ps") {
        if (a.size() > 1) cmd_ps_one(atoi(a[1].c_str())); else cmd_ps_all();
    }
    else if (cmd == "top") cmd_top();
    else if (cmd == "spawn") {
        if (a.size() < 2) { printf("usage: spawn <name> [burst_ticks] [mem_blocks]\n"); return; }
        int burst = (a.size() > 2) ? atoi(a[2].c_str()) : 10;
        int blocks = (a.size() > 3) ? atoi(a[3].c_str()) : 1;
        if (burst <= 0 || blocks < 0) { printf("spawn: burst must be > 0 and blocks >= 0\n"); return; }
        int pid = proc_create(a[1].c_str(), burst, blocks);
        if (pid == -1) printf("spawn: process table full\n");
        else if (pid == -2) printf("spawn: not enough free memory blocks (%d free)\n", mem_free());
        else printf("spawned PID %d (%s), burst %d ticks, %d block(s)\n", pid, a[1].c_str(), burst, blocks);
    }
    else if (cmd == "kill") {
        if (a.size() < 2) { printf("usage: kill <pid>\n"); return; }
        int pid = atoi(a[1].c_str());
        if (pid == 1) printf("kill: cannot kill the shell (PID 1)\n");
        else if (proc_kill(pid)) printf("killed PID %d\n", pid);
        else printf("kill: no running process with PID %d\n", pid);
    }
    else if (cmd == "trace") {
        if (a.size() > 1 && a[1] == "on")  { trace_enable(true);  printf("trace on\n"); }
        else if (a.size() > 1 && a[1] == "off") { trace_enable(false); printf("trace off\n"); }
        else trace_dump(a.size() > 1 ? atoi(a[1].c_str()) : 20);
    }
    else if (cmd == "pause")  { g_paused = true; g_steps_left = 0; printf("paused (use step [n] or resume)\n"); }
    else if (cmd == "resume") { g_paused = false; g_steps_left = 0; printf("resumed\n"); }
    else if (cmd == "step") {
        int n = (a.size() > 1) ? atoi(a[1].c_str()) : 1;
        if (n <= 0) n = 1;
        g_paused = true;                 // step always ends paused
        g_steps_left = n;
        printf("stepping %d tick(s), then pausing...\n", n);
    }
    else if (cmd == "mem") mem_print();
    else if (cmd == "run") {
        if (a.size() < 2) {
            printf("modules:\n");
            for (int i = 0; i < module_count(); i++)
                printf("  %-8s %s%s\n", module_at(i)->name, module_at(i)->description,
                       module_running(module_at(i)) ? "  [running]" : "");
            return;
        }
        Module* m = module_find(a[1].c_str());
        if (!m) { printf("run: no module named '%s' (try: run)\n", a[1].c_str()); return; }
        int pid = module_run(m);
        if (pid > 0) printf("module '%s' started as PID %d\n", m->name, pid);
        else if (pid == -3) printf("run: module '%s' is already running (PID %d)\n", m->name, m->pid);
        else if (pid == -2) printf("run: not enough free memory blocks\n");
        else printf("run: process table full\n");
    }
    else if (Module* m = module_find_command(cmd.c_str())) {
        // A module's own command: forward the whole line to the module as a MOD_CMD message.
        if (!module_running(m)) { printf("start the module first: run %s\n", m->name); return; }
        if (g_waiting) { printf("shell is still waiting for the previous reply\n"); return; }
        Message msg;
        memset(&msg, 0, sizeof(msg));
        msg.type = MOD_CMD;
        strncpy(msg.name, cmd.c_str(), sizeof(msg.name) - 1);
        strncpy(msg.payload, line.c_str(), sizeof(msg.payload) - 1);
        if (ipc_send(1, m->pid, msg) != IPC_OK) { printf("send failed (module mailbox full?)\n"); return; }
        g_waiting = true;
        g_wait_pid = m->pid;
        char why[24];
        snprintf(why, sizeof(why), "reply:%s", m->name);
        proc_block(proc_find(1), why);            // the shell is BLOCKED until the reply arrives
    }
    else printf("unknown command '%s' (type help)\n", cmd.c_str());
}

// ------------------------------------------------------------ line editor
void shell_init() {
    printf("Solus OS v0.1   [TICK_RATE_HZ=%d | NUM_CPUS=%d]\n", TICK_RATE_HZ, NUM_CPUS);
    printf("Type 'help' for commands.\n");
    prompt();
}

void shell_feed(int ch) {
    if (ch == '\r' || ch == '\n') {
        putchar('\n');
        execute(g_line);
        g_line.clear();
        if (!g_quit) prompt();
    } else if (ch == 8 || ch == 127) {                    // backspace
        if (!g_line.empty()) { g_line.pop_back(); printf("\b \b"); fflush(stdout); }
    } else if (ch >= 32 && ch < 127) {
        g_line.push_back((char)ch);
        putchar(ch);
        fflush(stdout);
    }
}

// Called every pass of the main loop (even while paused): collects module replies.
// The shell stays responsive, but is BLOCKED (see ps) until the module has actually run
// and answered, which needs scheduler ticks.
void shell_poll() {
    if (!g_waiting) return;
    PCB* sh = proc_find(1);
    Message m;
    bool printed = false;
    while (ipc_receive(1, &m, false) == 1) {
        if (m.type == MOD_REPLY) {
            printf("\r\x1b[K%s\n", m.payload);
            printed = true;
            if (m.arg1 == 0) g_waiting = false;           // last line of the reply
        }
    }
    if (g_waiting) {                                     // module died before answering?
        PCB* mp = proc_find(g_wait_pid);
        if (!mp || mp->state == P_EXIT) {
            printf("\r\x1b[K[shell] module ended before replying\n");
            g_waiting = false;
            printed = true;
            if (sh) proc_wake(sh);
        }
    }
    if (printed) { printf("solus> %s", g_line.c_str()); fflush(stdout); }
}
