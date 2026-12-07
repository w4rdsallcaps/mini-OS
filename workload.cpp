// workload.cpp - scripted workloads (see workload.h).
// A scripted process is an ordinary task: the scheduler calls script_step() once per tick it runs.
// Its progress is kept in its own PCB (script_id, script_pc, script_left).
#include "workload.h"
#include "ipc.h"
#include <cstdio>
#include <cstring>

// ---- the script table: add a line here to add a workload ----
static const Script g_scripts[] = {
    { "cpu",    "CPU-bound: WORK 8, then exit",                   2, 1,
      { {OP_WORK, 8} } },
    { "long",   "long CPU-bound: WORK 20 (shows preemption)",     1, 1,
      { {OP_WORK, 20} } },
    { "waiter", "WORK 3, WAIT for a message, WORK 2, then exit",  1, 3,
      { {OP_WORK, 3}, {OP_WAIT, 0}, {OP_WORK, 2} } },
    { "server", "forever: WORK 2, WAIT for a message, repeat",    1, 3,
      { {OP_WORK, 2}, {OP_WAIT, 0}, {OP_LOOP, 0} } },
    { "fs_busy", "background compute during FS demo: WORK 12",       2, 1,
      { {OP_WORK, 12} } },
    { "fs_burst","interleaved work/wait for Gantt demo",             1, 4,
      { {OP_WORK, 4}, {OP_WAIT, 0}, {OP_WORK, 4}, {OP_LOOP, 0} } },
};
static const int g_nscripts = (int)(sizeof(g_scripts) / sizeof(g_scripts[0]));

int script_count() { return g_nscripts; }

const Script* script_at(int i) { return (i >= 0 && i < g_nscripts) ? &g_scripts[i] : nullptr; }

const Script* script_find(const char* name) {
    for (int i = 0; i < g_nscripts; i++)
        if (strcmp(g_scripts[i].name, name) == 0) return &g_scripts[i];
    return nullptr;
}

// Moves the process to its next step. LOOP jumps back to step 0.
// After the last step, burst_left = 0 tells the scheduler the process is done (it exits this tick).
static void script_next(PCB& self, const Script* s) {
    self.script_pc++;
    self.script_left = 0;
    if (self.script_pc < s->nsteps && s->steps[self.script_pc].op == OP_LOOP) self.script_pc = 0;
    if (self.script_pc >= s->nsteps) {
        kern_trace(self, "script finished");
        self.burst_left = 0;
    }
}

// The task function of every scripted process: does one tick of the current step.
static void script_step(PCB& self) {
    const Script* s = script_at(self.script_id);
    if (!s) { self.burst_left = 0; return; }             // should not happen: just end the process
    const ScriptStep& st = s->steps[self.script_pc];
    char text[64];

    if (st.op == OP_WORK) {
        if (self.script_left == 0) {                     // first tick of this WORK step
            self.script_left = st.n;
            snprintf(text, sizeof(text), "step %d/%d: WORK %d tick(s)", self.script_pc + 1, s->nsteps, st.n);
            kern_trace(self, text);
        }
        self.script_left--;                              // this tick was one tick of work
        if (self.script_left == 0) script_next(self, s);
    } else if (st.op == OP_WAIT) {
        if (self.script_left == 0) {                     // announce the wait once
            self.script_left = 1;
            snprintf(text, sizeof(text), "step %d/%d: WAIT for a message", self.script_pc + 1, s->nsteps);
            kern_trace(self, text);
        }
        Message m;
        if (ipc_receive(self.pid, &m, true) != 1) return;    // mailbox empty: now BLOCKED, step ends
        m.payload[sizeof(m.payload) - 1] = '\0';
        snprintf(text, sizeof(text), "got \"%.32s\" from PID %d", m.payload, (int)m.src_pid);
        kern_trace(self, text);
        script_next(self, s);
    } else {                                             // OP_LOOP as a first step: nothing to do
        script_next(self, s);
    }
}

int script_spawn(const Script* s) {
    int pid = proc_create(s->name, -1, s->mem_blocks, script_step, "script_step");
    if (pid > 0) {
        PCB* p = proc_find(pid);
        p->script_id = (int)(s - g_scripts);             // it has not run yet: set before its first tick
        p->script_pc = 0;
        p->script_left = 0;
    }
    return pid;
}

void script_describe(const PCB& p, char* out, int outlen) {
    const Script* s = script_at(p.script_id);
    if (!s) { snprintf(out, outlen, "-"); return; }
    if (p.state == P_EXIT) { snprintf(out, outlen, "%s, ended", s->name); return; }
    const ScriptStep& st = s->steps[p.script_pc];
    if (st.op == OP_WORK)
        snprintf(out, outlen, "%s, step %d/%d: WORK %d (%d left)", s->name, p.script_pc + 1, s->nsteps,
                 st.n, p.script_left ? p.script_left : st.n);
    else
        snprintf(out, outlen, "%s, step %d/%d: WAIT for a message", s->name, p.script_pc + 1, s->nsteps);
}
