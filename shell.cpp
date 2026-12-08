#include "shell.h"
#include "kernel.h"
#include "config.h"
#include "mem.h"
#include "ipc.h"
#include "module.h"
#include "workload.h"
#include "fs_shell.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <climits>
#include <string>
#include <vector>
#include <sstream>

static const int   SHELL_PID      = 1;
static const int   MAX_LINE       = 120;               // longest line the shell accepts
static const int   MAX_MOD_LINE   = 63;                // a module command must fit in one payload
static const char* WAIT_KEYBOARD  = "keyboard input";  // waiting_for text while the shell is idle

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

// Strict number check: the whole word must be a whole number in [lo, hi].
// Returns true and sets *out if it is; otherwise prints "<cmd>: <what> must be ..." and returns false.
static bool parse_int(const std::string& word, int lo, int hi, int* out,
                      const char* cmd, const char* what) {
    char* end = nullptr;
    long v = strtol(word.c_str(), &end, 10);
    if (word.empty() || *end != '\0' || v < lo || v > hi) {
        printf("%s: %s must be a whole number from %d to %d (got '%s')\n", cmd, what, lo, hi, word.c_str());
        return false;
    }
    *out = (int)v;
    return true;
}

// ------------------------------------------------------------ the shell task (PID 1)
// The keyboard is read in main() (the "console driver"). The shell task itself only runs when a
// command was typed: it then goes back to sleep, so it does not use a CPU while you are thinking.
void shell_step(PCB& self) {
    if (g_waiting) return;                       // a reply is due: shell_poll() will finish the job
    proc_block(&self, WAIT_KEYBOARD);
}

// Called when Enter is pressed: the "keyboard interrupt" wakes the idle shell.
static void wake_shell_for_keyboard() {
    PCB* sh = proc_find(SHELL_PID);
    if (sh && sh->state == P_BLOCKED && strcmp(sh->waiting_for, WAIT_KEYBOARD) == 0)
        proc_wake(sh, "keyboard input");
}

// ------------------------------------------------------------ commands
static void cmd_help() {
    printf("General  : help, clear, time, exit\n"
           "Processes: ps, ps <pid>, top, kill <pid>, gantt [n]\n"
           "           spawn <name> [burst] [blocks]  plain workload (default burst 10, 1 block)\n"
           "           spawn <script>                 scripted workload (see: scripts)\n"
           "           send <pid> <text>              message a process (wakes a WAITing script)\n"
           "Memory   : mem\n"
           "Debug    : trace [n], trace on|off, pause, step [n], resume\n"
           "           (step also pauses when the system is running)\n"
           "Module   : run <module>   (run alone lists modules)\n"
           "File Sys : touch <f>, rm <f>, mv <o> <n>, open <f>, close <fd>\n"
           "           write <f> <text>, cat <f>, ls, fsmap, fsstat\n");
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
    printf("%-4s %-*s %-8s %-4s %-10s %s\n", "PID", MAX_NAME, "NAME", "STATE", "CPU", "CPU_TICKS",
           "WAITING_FOR");
    PCB* t = proc_table();
    for (int i = 0; i < MAX_PROCS; i++)
        if (t[i].in_use) {
            char cpu[16];
            if (t[i].cpu >= 0) snprintf(cpu, sizeof(cpu), "%d", t[i].cpu); else snprintf(cpu, sizeof(cpu), "-");
            printf("%-4d %-*s %-8s %-4s %-10u %s\n", t[i].pid, MAX_NAME, t[i].name,
                   state_name(t[i].state), cpu, t[i].cpu_ticks, t[i].waiting_for);
        }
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
    if (p->script_id >= 0) {
        char s[64];
        script_describe(*p, s, sizeof(s));
        printf("Script       : %s\n", s);
    } else {
        printf("Burst left   : %d%s\n", p->burst_left, p->burst_left < 0 ? " (runs until killed)" : "");
    }
    printf("Created at   : tick %u\n", p->created_tick);
    printf("Mailbox len  : %d\n", p->mailbox_len);
    printf("Memory held  : %d block(s)\n", p->mem_blocks);
}

static void cmd_top() {
    printf("== Solus top | tick %u (%.1f s) | %d CPUs | quantum %d%s ==\n", g_ticks,
           (double)g_ticks / TICK_RATE_HZ, NUM_CPUS, TIME_QUANTUM, g_paused ? " | PAUSED" : "");
    printf("-- Processes --\n");
    cmd_ps_all();
    printf("-- CPUs (utilization = busy ticks / total ticks) --\n");
    for (int c = 0; c < NUM_CPUS; c++) {
        int pct = g_cpus[c].total_ticks ? (int)(100u * g_cpus[c].busy_ticks / g_cpus[c].total_ticks) : 0;
        printf("CPU%d ", c);
        bar(pct);
        if (g_cpus[c].current_pid >= 0) printf("  running PID %d", g_cpus[c].current_pid);
        else printf("  idle");
        printf("\n");
    }
    int rq[MAX_PROCS];
    int n = rq_snapshot(rq, MAX_PROCS);
    printf("Ready queue (front first):");
    if (n == 0) printf(" (empty)");
    for (int i = 0; i < n; i++) printf(" %d", rq[i]);
    printf("\n-- Memory --\n");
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

static void cmd_scripts() {
    printf("scripted workloads (start with: spawn <script>):\n");
    for (int i = 0; i < script_count(); i++) {
        const Script* s = script_at(i);
        printf("  %-8s %d block(s)  %s\n", s->name, s->mem_blocks, s->description);
    }
}

static void cmd_spawn(const std::vector<std::string>& a) {
    if (a.size() < 2 || a.size() > 4) {
        printf("usage: spawn <name> [burst_ticks] [mem_blocks]   or   spawn <script>\n");
        return;
    }
    const char* name = a[1].c_str();
    if ((int)a[1].size() >= MAX_NAME) { printf("spawn: name too long (max %d characters)\n", MAX_NAME - 1); return; }

    const Script* s = script_find(name);
    if (s && a.size() == 2) {                    // a script name alone = scripted workload
        int pid = script_spawn(s);
        if (pid == -1) printf("spawn: process table full\n");
        else if (pid == -2) printf("spawn: not enough free memory blocks (%d free)\n", mem_free());
        else printf("spawned PID %d (script '%s', %d block(s)): %s\n", pid, s->name, s->mem_blocks, s->description);
        return;
    }
    int burst = 10, blocks = 1;
    if (a.size() > 2 && !parse_int(a[2], 1, 100000, &burst, "spawn", "burst")) return;
    if (a.size() > 3 && !parse_int(a[3], 0, MEM_BLOCKS, &blocks, "spawn", "blocks")) return;
    int pid = proc_create(name, burst, blocks);
    if (pid == -1) printf("spawn: process table full\n");
    else if (pid == -2) printf("spawn: not enough free memory blocks (%d free)\n", mem_free());
    else printf("spawned PID %d (%s), burst %d ticks, %d block(s)\n", pid, name, burst, blocks);
}

// send <pid> <text>: the shell sends a USER_MSG through ipc_send. A BLOCKED receiver wakes up.
static void cmd_send(const std::vector<std::string>& a, const std::string& line) {
    if (a.size() < 3) { printf("usage: send <pid> <text>\n"); return; }
    int pid;
    if (!parse_int(a[1], 1, INT_MAX, &pid, "send", "pid")) return;
    if (pid == SHELL_PID) { printf("send: the shell cannot send to itself\n"); return; }
    // the text is everything after the pid word, as typed
    size_t pos = line.find(a[1], line.find(a[0]) + a[0].size()) + a[1].size();
    while (pos < line.size() && line[pos] == ' ') pos++;
    std::string text = line.substr(pos);
    Message m;
    memset(&m, 0, sizeof(m));
    m.type = USER_MSG;
    strncpy(m.payload, text.c_str(), sizeof(m.payload) - 1);
    if (text.size() > sizeof(m.payload) - 1) printf("send: text cut to %d characters\n", (int)sizeof(m.payload) - 1);
    int r = ipc_send(SHELL_PID, pid, m);
    if (r == IPC_OK) printf("sent to PID %d: \"%s\"\n", pid, m.payload);
    else if (r == IPC_ERR_FULL) printf("send: PID %d's mailbox is full (message dropped)\n", pid);
    else printf("send: no running process with PID %d\n", pid);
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
        int pid;
        if (a.size() == 1) cmd_ps_all();
        else if (parse_int(a[1], 1, INT_MAX, &pid, "ps", "pid")) cmd_ps_one(pid);
    }
    else if (cmd == "top") cmd_top();
    else if (cmd == "scripts") cmd_scripts();
    else if (cmd == "spawn") cmd_spawn(a);
    else if (cmd == "send") cmd_send(a, line);
    else if (cmd == "gantt") {
        int n = GANTT_LEN;
        if (a.size() > 1 && !parse_int(a[1], 1, GANTT_LEN, &n, "gantt", "n")) return;
        gantt_print(n);
    }
    else if (cmd == "kill") {
        int pid;
        if (a.size() < 2) { printf("usage: kill <pid>\n"); return; }
        if (!parse_int(a[1], 1, INT_MAX, &pid, "kill", "pid")) return;
        if (pid == SHELL_PID) printf("kill: cannot kill the shell (PID 1)\n");
        else if (proc_kill(pid)) printf("killed PID %d\n", pid);
        else printf("kill: no running process with PID %d\n", pid);
    }
    else if (cmd == "trace") {
        int n = 20;
        if (a.size() > 1 && a[1] == "on")  { trace_enable(true);  printf("trace on\n"); }
        else if (a.size() > 1 && a[1] == "off") { trace_enable(false); printf("trace off\n"); }
        else if (a.size() == 1 || parse_int(a[1], 1, TRACE_SIZE, &n, "trace", "n")) trace_dump(n);
    }
    else if (cmd == "pause")  { g_paused = true; g_steps_left = 0; printf("paused (use step [n] or resume)\n"); }
    else if (cmd == "resume") { g_paused = false; g_steps_left = 0; printf("resumed\n"); }
    else if (cmd == "step") {
        int n = 1;
        if (a.size() > 1 && !parse_int(a[1], 1, 100000, &n, "step", "n")) return;
        bool was_running = !g_paused;
        g_paused = true;                 // step always ends paused
        g_steps_left = n;
        printf("stepping %d tick(s), then pausing...%s\n", n, was_running ? " (system was running: now paused)" : "");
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
    else if (fs_shell_try_execute(a, line, g_waiting, g_wait_pid)) {
        //handled by fs_shell
    }
    else if (Module* m = module_find_command(cmd.c_str())) {
        // A module's own command: forward the whole line to the module as a MOD_CMD message.
        if (!module_running(m)) { printf("start the module first: run %s\n", m->name); return; }
        if (g_waiting) { printf("shell is still waiting for the previous reply\n"); return; }
        if ((int)line.size() > MAX_MOD_LINE) {
            printf("%s: command too long (max %d characters)\n", cmd.c_str(), MAX_MOD_LINE);
            return;
        }
        Message msg;
        memset(&msg, 0, sizeof(msg));
        msg.type = MOD_CMD;
        strncpy(msg.name, cmd.c_str(), sizeof(msg.name) - 1);
        strncpy(msg.payload, line.c_str(), sizeof(msg.payload) - 1);
        if (ipc_send(SHELL_PID, m->pid, msg) != IPC_OK) { printf("send failed (module mailbox full?)\n"); return; }
        g_waiting = true;
        g_wait_pid = m->pid;
        char why[24];
        snprintf(why, sizeof(why), "reply:%s", m->name);
        proc_block(proc_find(SHELL_PID), why);   // the shell is BLOCKED until the reply arrives
    }
    else printf("unknown command '%s' (type help)\n", cmd.c_str());
}

// ------------------------------------------------------------ line editor
void shell_init() {
    printf("Solus OS v0.2   [TICK_RATE_HZ=%d | NUM_CPUS=%d]\n", TICK_RATE_HZ, NUM_CPUS);
    printf("Type 'help' for commands.\n");
    prompt();
}

void shell_feed(int ch) {
    if (ch == '\r' || ch == '\n') {
        putchar('\n');
        if (!g_line.empty()) wake_shell_for_keyboard();   // wake first, so a module command can re-block it
        execute(g_line);
        g_line.clear();
        if (!g_quit) prompt();
    } else if (ch == 8 || ch == 127) {                    // backspace
        if (!g_line.empty()) { g_line.pop_back(); printf("\b \b"); fflush(stdout); }
    } else if (ch >= 32 && ch < 127) {
        if ((int)g_line.size() >= MAX_LINE) return;      // line full: ignore extra characters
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
    PCB* sh = proc_find(SHELL_PID);
    Message m;
    bool printed = false;
    while (ipc_receive(SHELL_PID, &m, false) == 1) {
        if (m.type == MOD_REPLY) {
            printf("\r\x1b[K%s\n", m.payload);
            printed = true;
            if (m.arg1 == 0) g_waiting = false;           // last line of the reply
        }else if (m.type ==FS_REPLY) {
            if (fs_shell_on_reply(m, g_waiting)) printed = true;
        }
    }
    if (g_waiting) {                                     // module died before answering?
        PCB* mp = proc_find(g_wait_pid);
        if (!mp || mp->state == P_EXIT) {
            printf("\r\x1b[K[shell] module ended before replying\n");
            fs_shell_abort();
            g_waiting = false;
            printed = true;
            if (sh) proc_wake(sh, "module ended");
        }
    }
    if (printed) { printf("solus> %s", g_line.c_str()); fflush(stdout); }
}
