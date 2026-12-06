// module.h - the module hook: register a module, `run <module>` starts it as its own task,
// and the shell forwards the module's own commands to it as MOD_CMD messages.
#pragma once
#include "kernel.h"

struct Module {
    const char* name;                    // used by `run <name>`
    const char* description;
    int         mem_blocks;              // memory the task needs when it starts
    TaskStep    step;                    // the module's task function
    const char* const* commands;         // its own shell commands, ending with nullptr
    int         pid;                     // 0 = not started
};

void    modules_init();                  // register every module here (one line per module)
void    module_register(const Module& m);
int     module_count();
Module* module_at(int i);
Module* module_find(const char* name);
Module* module_find_command(const char* word);
bool    module_running(Module* m);
int     module_run(Module* m);           // PID; -1 table full, -2 no memory, -3 already running
