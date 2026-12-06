// demo_module.cpp - a tiny example module. It proves the whole chain works:
//   shell -> MOD_CMD message -> module mailbox -> module task -> MOD_REPLY -> shell,
// plus kernel calls (trace, metrics, memory). fs_server should follow the same pattern.
#include "demo_module.h"
#include "module.h"
#include "ipc.h"
#include <cstdio>
#include <cstring>
#include <cctype>

static int g_handled = 0;
static int g_inited_pid = -1;

static void demo_step(PCB& self) {
    if (g_inited_pid != self.pid) {                    // first tick of this run
        g_inited_pid = self.pid;
        g_handled = 0;
        int r = kern_mem_alloc(self, 2);               // kernel call: 2 more blocks
        kern_trace(self, r == 0 ? "started, +2 memory blocks" : "started, memory request failed");
        kern_metrics(self, "messages handled: 0");
    }
    Message m;
    if (ipc_receive(self.pid, &m, true) != 1) return;  // nothing waiting: now BLOCKED, step ends
    if (m.type != MOD_CMD) return;

    char reply[64];
    if (strncmp(m.payload, "echo", 4) == 0) {
        const char* text = m.payload + 4;
        while (*text == ' ') text++;
        snprintf(reply, sizeof(reply), "ECHO: ");
        size_t n = strlen(reply);
        for (const char* c = text; *c && n < sizeof(reply) - 1; c++) reply[n++] = (char)toupper((unsigned char)*c);
        reply[n] = '\0';
    } else {
        snprintf(reply, sizeof(reply), "handled %d message(s) so far", g_handled);
    }
    g_handled++;
    char met[METRICS_TEXT];
    snprintf(met, sizeof(met), "messages handled: %d", g_handled);
    kern_metrics(self, met);
    kern_trace(self, "handled one MOD_CMD");
    ipc_reply_text(self, m, reply, false);
}

static const char* const DEMO_CMDS[] = { "echo", "count", nullptr };

void register_demo_module() {
    Module m = { "demo", "echo test module (proves IPC + module hook)", 2, demo_step, DEMO_CMDS, 0 };
    module_register(m);
}
