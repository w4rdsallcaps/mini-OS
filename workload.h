// workload.h - scripted workloads: a process that follows a short, named list of steps.
//   WORK n : use the CPU for n ticks
//   WAIT   : wait for a message (the process is BLOCKED until `send <pid> <text>` arrives)
//   LOOP   : go back to the first step (the process then runs until killed)
// When the last step is done the process exits by itself and its memory is freed.
#pragma once
#include "kernel.h"

enum ScriptOp { OP_WORK, OP_WAIT, OP_LOOP };

struct ScriptStep {
    ScriptOp op;
    int      n;                  // ticks for WORK; unused for WAIT / LOOP
};

constexpr int SCRIPT_MAX_STEPS = 6;

struct Script {
    const char* name;            // used by `spawn <name>`
    const char* description;
    int         mem_blocks;      // memory the process asks for when it is created
    int         nsteps;
    ScriptStep  steps[SCRIPT_MAX_STEPS];
};

int           script_count();
const Script* script_at(int i);
const Script* script_find(const char* name);      // nullptr if there is no script with that name
int           script_spawn(const Script* s);      // PID; -1 table full; -2 not enough memory
// Writes a short progress line for `ps <pid>`, e.g. "waiter, step 2/3: WAIT for a message".
void          script_describe(const PCB& p, char* out, int outlen);
