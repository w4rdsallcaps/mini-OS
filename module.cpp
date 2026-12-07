#include "module.h"
#include "demo_module.h"
#include "fs_mock.h"
#include <cstring>

static Module g_modules[MAX_MODULES];
static int    g_count = 0;

void module_register(const Module& m) {
    if (g_count < MAX_MODULES) g_modules[g_count++] = m;
}
int     module_count() { return g_count; }
Module* module_at(int i) { return (i >= 0 && i < g_count) ? &g_modules[i] : nullptr; }

Module* module_find(const char* name) {
    for (int i = 0; i < g_count; i++)
        if (strcmp(g_modules[i].name, name) == 0) return &g_modules[i];
    return nullptr;
}
Module* module_find_command(const char* word) {
    for (int i = 0; i < g_count; i++)
        for (int c = 0; g_modules[i].commands && g_modules[i].commands[c]; c++)
            if (strcmp(g_modules[i].commands[c], word) == 0) return &g_modules[i];
    return nullptr;
}

bool module_running(Module* m) {
    if (m->pid <= 0) return false;
    PCB* p = proc_find(m->pid);
    return p && p->state != P_EXIT;
}

int module_run(Module* m) {
    if (module_running(m)) return -3;
    int pid = proc_create(m->name, -1, m->mem_blocks, m->step, "module_step");
    if (pid > 0) m->pid = pid;
    return pid;
}

// >>> Add your module here: one register call per module. <<<
void modules_init() {
    register_demo_module();
    register_fs_mock();
    // register_fs_module();     // <- the File Management module (fs_server) goes here
}
