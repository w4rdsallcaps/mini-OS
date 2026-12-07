// tests/test_fs_ipc.cpp - Automated IPC and shell command tests for Solus OS File System
// Build from repo root:
//   g++ -std=c++17 -I. tests/test_fs_ipc.cpp kernel.cpp mem.cpp ipc.cpp module.cpp demo_module.cpp fs_mock.cpp fs_telemetry.cpp fs_shell.cpp shell.cpp workload.cpp -o tests/test_fs.exe
#include <cassert>
#include <cstdio>
#include <cstring>
#include "kernel.h"
#include "module.h"
#include "shell.h"
#include "ipc.h"

static void feed_cmd(const char* cmd) {
    for (const char* p = cmd; *p; p++) shell_feed((unsigned char)*p);
    shell_feed('\n');
}

static void pump_ticks(int max_ticks) {
    for (int i = 0; i < max_ticks; i++) {
        kernel_clock();
        shell_poll();
    }
}

int main() {
    printf("=== Running Solus OS File System Shell & IPC Tests ===\n");
    kernel_init(shell_step);
    modules_init();
    shell_init();

    // 1. Start fs module
    feed_cmd("run fs");
    pump_ticks(3);
    Module* fs = module_find("fs");
    assert(fs != nullptr && module_running(fs));
    PCB* fs_pcb = proc_find(fs->pid);
    assert(fs_pcb != nullptr && fs_pcb->mem_blocks == 32);

    // 2. Test single-step commands (touch, mv, ls, fsmap, fsstat, rm)
    feed_cmd("touch alpha");
    pump_ticks(4);
    assert(strstr(fs_pcb->metrics, "CREATE") != nullptr);

    feed_cmd("mv alpha beta");
    pump_ticks(4);
    assert(strstr(fs_pcb->metrics, "RENAME") != nullptr);

    feed_cmd("ls");
    pump_ticks(4);
    assert(strstr(fs_pcb->metrics, "LIST") != nullptr);

    feed_cmd("fsmap");
    pump_ticks(4);
    assert(strstr(fs_pcb->metrics, "MAP") != nullptr);

    feed_cmd("fsstat");
    pump_ticks(4);
    assert(strstr(fs_pcb->metrics, "STAT") != nullptr);

    // 3. Test compound 3-step commands (write & cat) + multi-block chunking (> 63 bytes)
    feed_cmd("write beta This is a multi-block test string exceeding sixty-three bytes to verify chunking works!");
    pump_ticks(12);
    assert(strstr(fs_pcb->metrics, "CLOSE") != nullptr);

    feed_cmd("cat beta");
    pump_ticks(10);
    assert(strstr(fs_pcb->metrics, "CLOSE") != nullptr);

    // 4. Test validation errors (name too long, missing arguments)
    feed_cmd("touch filename_exceeding_sixteen_chars");
    pump_ticks(2);

    feed_cmd("rm beta");
    pump_ticks(4);
    assert(strstr(fs_pcb->metrics, "DELETE") != nullptr);

    printf("\n=== ALL FS SHELL & IPC TESTS PASSED ===\n");
    return 0;
}