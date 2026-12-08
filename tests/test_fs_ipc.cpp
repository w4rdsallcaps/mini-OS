// tests/test_fs_ipc.cpp - End-to-end integration test for shell + kernel + ipc + fs_shell + fs_server.
// Build from the project folder:
//   g++ -std=c++17 -Wall -Wextra -O2 -I. tests/test_fs_ipc.cpp kernel.cpp mem.cpp ipc.cpp module.cpp demo_module.cpp fs_core.cpp fs_files.cpp fs_server.cpp fs_telemetry.cpp fs_shell.cpp shell.cpp workload.cpp -o ipc_test.exe
#include <cstdio>
#include <cstring>
#include <string>
#ifdef _WIN32
#include <io.h>
#define DUP_FD    _dup
#define DUP2_FD   _dup2
#define CLOSE_FD  _close
#define FILENO_FP _fileno
#else
#include <unistd.h>
#define DUP_FD    dup
#define DUP2_FD   dup2
#define CLOSE_FD  close
#define FILENO_FP fileno
#endif
#include "config.h"
#include "kernel.h"
#include "mem.h"
#include "ipc.h"
#include "module.h"
#include "shell.h"
#include "fs_core.h"
#include "fs_files.h"

static int g_fail = 0;
static std::string g_all_captured;

static void check(const char* what, bool ok) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) g_fail++;
}

static bool has_ansi_color(const std::string& s) {
    return s.find("\x1b[3") != std::string::npos ||
           s.find("\x1b[9") != std::string::npos ||
           s.find("\x1b[1m") != std::string::npos ||
           s.find("\x1b[0m") != std::string::npos;
}

static bool has_forbidden_ansi_color(const std::string& s) {
    return s.find("\x1b[33m") != std::string::npos ||
           s.find("\x1b[34m") != std::string::npos ||
           s.find("\x1b[35m") != std::string::npos ||
           s.find("\x1b[36m") != std::string::npos ||
           s.find("\x1b[37m") != std::string::npos ||
           s.find("\x1b[90m") != std::string::npos ||
           s.find("\x1b[9")   != std::string::npos ||
           s.find("\x1b[1m")  != std::string::npos;
}

static void feed_cmd(const char* cmd) {
    for (const char* p = cmd; *p; p++) shell_feed((unsigned char)*p);
    shell_feed('\n');
}

static void pump_ticks(int n) {
    for (int i = 0; i < n; i++) {
        kernel_clock();
        shell_poll();
    }
}

template <typename Fn>
static std::string capture_stdout(Fn fn, bool echo = true) {
    const char* cap_path = "_solus_ipc_test_cap.tmp";
    fflush(stdout);
    int saved = DUP_FD(FILENO_FP(stdout));
    FILE* f = fopen(cap_path, "wb+");
    if (saved < 0 || !f) {
        if (saved >= 0) CLOSE_FD(saved);
        if (f) { fclose(f); remove(cap_path); }
        fn();
        return "";
    }
    DUP2_FD(FILENO_FP(f), FILENO_FP(stdout));
    fn();
    fflush(stdout);
    DUP2_FD(saved, FILENO_FP(stdout));
    CLOSE_FD(saved);

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    std::string out;
    if (sz > 0) {
        out.resize((size_t)sz);
        fseek(f, 0, SEEK_SET);
        size_t nread = fread(&out[0], 1, (size_t)sz, f);
        out.resize(nread);
    }
    fclose(f);
    remove(cap_path);

    if (echo && !out.empty()) {
        fwrite(out.data(), 1, out.size(), stdout);
        fflush(stdout);
    }
    g_all_captured += out;
    return out;
}

int main() {
    printf("=== Solus OS Integration Test (shell + kernel + fs_server) ===\n");
    kernel_init(shell_step);
    modules_init();

    // 0. Plain-text prompt & snapshot readability checks: banner, idle gantt, ps 1 CPU '-', clean help
    std::string out_init = capture_stdout([]() { shell_init(); });
    check("shell_init prints 'run fs' startup hint and plain solus> prompt without ANSI color",
          out_init.find("'run fs' to start the file system.") != std::string::npos &&
          out_init.find("solus> ") != std::string::npos &&
          !has_ansi_color(out_init) &&
          out_init.find("\x1b[") == std::string::npos);

    // Pump 25 ticks so tick 1 runs shell_step->BLOCKED and ticks 6..25 are all idle
    pump_ticks(25);

    std::string out_gantt_idle = capture_stdout([]() { feed_cmd("gantt"); });
    check("gantt defaults to 20 ticks (ticks 6..25)",
          out_gantt_idle.find("Gantt chart, ticks 6..25") != std::string::npos);
    check("gantt prints tick-number ruler (10 and 20)",
          out_gantt_idle.find("10") != std::string::npos &&
          out_gantt_idle.find("20") != std::string::npos &&
          out_gantt_idle.find('|') != std::string::npos);
    check("gantt prints Legend: (all idle) when window has no busy ticks",
          out_gantt_idle.find("Legend: (all idle)") != std::string::npos);
    check("gantt emits zero ANSI escapes",
          !has_ansi_color(out_gantt_idle) &&
          out_gantt_idle.find("\x1b[") == std::string::npos);

    std::string out_ps1 = capture_stdout([]() { feed_cmd("ps 1"); });
    check("ps 1 prints CPU '-' when not running (never '-1') without ANSI color",
          out_ps1.find("CPU          : -") != std::string::npos &&
          out_ps1.find("CPU          : -1") == std::string::npos &&
          !has_ansi_color(out_ps1) &&
          out_ps1.find("\x1b[") == std::string::npos);

    std::string out_help = capture_stdout([]() { feed_cmd("help"); });
    check("help lists scripts, ls [-l], and kill example (no color command)",
          out_help.find("scripts") != std::string::npos &&
          out_help.find("ls [-l]") != std::string::npos &&
          out_help.find("kill <pid> (e.g. kill 2)") != std::string::npos &&
          out_help.find("color") == std::string::npos);
    check("help keeps demo module commands, omits blank module fs line, zero ANSI color",
          out_help.find("module demo") != std::string::npos &&
          out_help.find("echo count") != std::string::npos &&
          out_help.find("module fs") == std::string::npos &&
          !has_ansi_color(out_help) &&
          out_help.find("\x1b[") == std::string::npos);

    // 1. Module startup & kernel memory allocation
    std::string out_run_fs = capture_stdout([]() {
        feed_cmd("run fs");
        pump_ticks(3);
    });
    Module* fs = module_find("fs");
    check("fs module started", fs != nullptr && module_running(fs));
    check("run fs success response is green with plain solus> prompt",
          out_run_fs.find("\x1b[32mmodule 'fs' started as PID ") != std::string::npos &&
          out_run_fs.find("\x1b[0m\nsolus> ") != std::string::npos &&
          !has_forbidden_ansi_color(out_run_fs));
    PCB* fs_pcb = fs ? proc_find(fs->pid) : nullptr;
    check("fs holds 32 kernel memory blocks", fs_pcb != nullptr && fs_pcb->mem_blocks == 32);

    // 1b. Empty directory ls / ls -l and ls usage validation
    PCB* sh = proc_find(1);
    std::string out_ls_empty = capture_stdout([]() {
        feed_cmd("ls");
        pump_ticks(4);
    });
    check("ls on empty dir prints no '(no files)', no 'blocks used', no ANSI color, returns to prompt",
          out_ls_empty == "ls\nsolus> " &&
          out_ls_empty.find("(no files)") == std::string::npos &&
          out_ls_empty.find("blocks used") == std::string::npos &&
          out_ls_empty.find("NAME") == std::string::npos &&
          !has_ansi_color(out_ls_empty) &&
          sh != nullptr && sh->state == P_BLOCKED && strcmp(sh->waiting_for, "keyboard input") == 0);

    std::string out_lsl_empty = capture_stdout([]() {
        feed_cmd("ls -l");
        pump_ticks(4);
    });
    check("ls -l on empty dir prints no header/footer, no ANSI color, returns to prompt",
          out_lsl_empty == "ls -l\nsolus> " &&
          out_lsl_empty.find("(no files)") == std::string::npos &&
          out_lsl_empty.find("blocks used") == std::string::npos &&
          out_lsl_empty.find("NAME") == std::string::npos &&
          !has_ansi_color(out_lsl_empty) &&
          sh != nullptr && sh->state == P_BLOCKED && strcmp(sh->waiting_for, "keyboard input") == 0);

    std::string out_ls_extra = capture_stdout([]() {
        feed_cmd("ls extra");
    });
    check("ls extra prints red 'usage: ls [-l]' with plain solus> prompt",
          out_ls_extra.find("\x1b[31musage: ls [-l]\x1b[0m\nsolus> ") != std::string::npos &&
          !has_forbidden_ansi_color(out_ls_extra));

    // 2. Basic create & write
    std::string out_touch = capture_stdout([]() {
        feed_cmd("touch alpha");
        pump_ticks(4);
    });
    check("touch alpha created file", fs_find("alpha") >= 0);
    check("OK: response uses green ANSI with plain solus> prompt",
          out_touch.find("\x1b[32mOK: created 'alpha'\x1b[0m\nsolus> ") != std::string::npos &&
          !has_forbidden_ansi_color(out_touch));

    feed_cmd("write alpha hello solus");
    pump_ticks(12);
    int idx = fs_find("alpha");
    const DirEntry* e = fs_dir_entry(idx);
    check("write alpha hello solus sets size 11", e != nullptr && e->size == 11);

    // 3. Multi-block write (100 chars -> 2 FS blocks) + cat completion
    const char* text100 =
        "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZab";
    char cmd_buf[128];
    snprintf(cmd_buf, sizeof(cmd_buf), "write alpha %s", text100);
    feed_cmd(cmd_buf);
    pump_ticks(20);
    e = fs_dir_entry(fs_find("alpha"));
    int files = 0, used = 0, total = 0;
    fs_stats(&files, &used, &total);
    check("multi-block write sets size 100 and uses 2 blocks",
          e != nullptr && e->size == 100 && used == 2);

    std::string out_cat = capture_stdout([]() {
        feed_cmd("cat alpha");
        pump_ticks(20);
    });
    check("cat alpha closes fd cleanly", fs_open_count() == 0);
    check("cat alpha outputs exact raw 100-char string with zero ANSI color",
          out_cat.find(std::string(text100) + "\n") != std::string::npos &&
          !has_ansi_color(out_cat));

    // Check fsmap byte totals + busy gantt legend + top/mem (all plain text, zero ANSI color)
    std::string out_fsmap = capture_stdout([]() {
        feed_cmd("fsmap");
        pump_ticks(6);
    });
    check("fsmap displays block and byte totals (128/8192 B) without ANSI color",
          out_fsmap.find("used 2/128 blocks (128/8192 B)") != std::string::npos &&
          !has_ansi_color(out_fsmap));

    std::string out_gantt_busy = capture_stdout([]() { feed_cmd("gantt"); });
    check("gantt after activity shows non-idle legend with PID without ANSI color",
          out_gantt_busy.find("Legend:") != std::string::npos &&
          out_gantt_busy.find("Legend: (all idle)") == std::string::npos &&
          out_gantt_busy.find("(PID ") != std::string::npos &&
          !has_ansi_color(out_gantt_busy) &&
          out_gantt_busy.find("\x1b[") == std::string::npos);

    std::string out_top = capture_stdout([]() { feed_cmd("top"); });
    check("top shows CPU count and memory byte totals without ANSI color",
          out_top.find(NUM_CPUS == 1 ? "1 CPU |" : "CPUs |") != std::string::npos &&
          out_top.find(" B)") != std::string::npos &&
          !has_ansi_color(out_top) &&
          out_top.find("\x1b[") == std::string::npos);

    std::string out_mem = capture_stdout([]() { feed_cmd("mem"); });
    check("mem displays block map and owners without ANSI color",
          out_mem.find("Memory:") != std::string::npos &&
          out_mem.find("Owners:") != std::string::npos &&
          !has_ansi_color(out_mem) &&
          out_mem.find("\x1b[") == std::string::npos);

    // 4. Overwrite replacement: writing short text replaces old 100-byte contents
    feed_cmd("write alpha hi");
    pump_ticks(12);
    e = fs_dir_entry(fs_find("alpha"));
    fs_stats(&files, &used, &total);
    char readback[32];
    memset(readback, 0, sizeof(readback));
    int rlen = fs_read_at(fs_find("alpha"), 0, readback, (int)sizeof(readback) - 1);
    check("overwrite write shrinks file to 2 bytes and 1 block",
          e != nullptr && e->size == 2 && used == 1 && rlen == 2 && strcmp(readback, "hi") == 0);

    // 5. Rename, open-file protection (ERR_BUSY), close, delete
    feed_cmd("mv alpha beta");
    pump_ticks(4);
    check("mv alpha -> beta", fs_find("alpha") == ERR_NOTFOUND && fs_find("beta") >= 0);

    feed_cmd("open beta");
    pump_ticks(4);
    check("open beta opens fd 0", fs_open_count() == 1);

    std::string out_rm_busy = capture_stdout([]() {
        feed_cmd("rm beta");
        pump_ticks(4);
    });
    check("rm beta blocked while open", fs_find("beta") >= 0);
    check("ERR: response uses red ANSI with plain solus> prompt",
          out_rm_busy.find("\x1b[31mERR:") != std::string::npos &&
          out_rm_busy.find("\x1b[0m\nsolus> ") != std::string::npos &&
          !has_forbidden_ansi_color(out_rm_busy));

    feed_cmd("write beta blocked");
    pump_ticks(8);
    e = fs_dir_entry(fs_find("beta"));
    check("write beta blocked while open", e != nullptr && e->size == 2);

    feed_cmd("close 0");
    pump_ticks(4);
    check("close 0 closes fd", fs_open_count() == 0);

    feed_cmd("rm beta");
    pump_ticks(4);
    fs_stats(&files, &used, &total);
    check("rm beta succeeds after close", fs_find("beta") == ERR_NOTFOUND && used == 0);

    // 5b. Linux-style ls, ls -l (1 file, multiple files, multi-line wrapping)
    feed_cmd("touch alpha");
    pump_ticks(4);
    feed_cmd("write alpha hi");
    pump_ticks(12);

    std::string out_ls_one = capture_stdout([]() {
        feed_cmd("ls");
        pump_ticks(4);
    });
    check("ls with 1 file prints 'alpha' only (no header/footer/ANSI color)",
          out_ls_one.find("\r\x1b[Kalpha\n") != std::string::npos &&
          out_ls_one.find("NAME") == std::string::npos &&
          out_ls_one.find("blocks used") == std::string::npos &&
          !has_ansi_color(out_ls_one) &&
          sh != nullptr && sh->state == P_BLOCKED && strcmp(sh->waiting_for, "keyboard input") == 0);

    std::string out_lsl_one = capture_stdout([]() {
        feed_cmd("ls -l");
        pump_ticks(4);
    });
    check("ls -l with 1 file prints header and single row with no footer",
          out_lsl_one.find("\r\x1b[KNAME             SIZE   FIRST_BLK\n") != std::string::npos &&
          out_lsl_one.find("\r\x1b[Kalpha            2 B    0\n") != std::string::npos &&
          out_lsl_one.find("blocks used") == std::string::npos &&
          !has_ansi_color(out_lsl_one) &&
          sh != nullptr && sh->state == P_BLOCKED && strcmp(sh->waiting_for, "keyboard input") == 0);

    feed_cmd("touch beta");
    pump_ticks(4);

    std::string out_ls_multi = capture_stdout([]() {
        feed_cmd("ls");
        pump_ticks(4);
    });
    check("ls with multiple files prints 'alpha  beta' only (no header/footer/ANSI color)",
          out_ls_multi.find("\r\x1b[Kalpha  beta\n") != std::string::npos &&
          out_ls_multi.find("NAME") == std::string::npos &&
          out_ls_multi.find("FIRST_BLK") == std::string::npos &&
          out_ls_multi.find("blocks used") == std::string::npos &&
          !has_ansi_color(out_ls_multi) &&
          sh != nullptr && sh->state == P_BLOCKED && strcmp(sh->waiting_for, "keyboard input") == 0);

    std::string out_lsl_multi = capture_stdout([]() {
        feed_cmd("ls -l");
        pump_ticks(6);
    });
    check("ls -l prints header and file rows with no 'blocks used' footer or ANSI color",
          out_lsl_multi.find("\r\x1b[KNAME             SIZE   FIRST_BLK\n") != std::string::npos &&
          out_lsl_multi.find("\r\x1b[Kalpha            2 B    0\n") != std::string::npos &&
          out_lsl_multi.find("\r\x1b[Kbeta             0 B    -\n") != std::string::npos &&
          out_lsl_multi.find("blocks used") == std::string::npos &&
          !has_ansi_color(out_lsl_multi) &&
          sh != nullptr && sh->state == P_BLOCKED && strcmp(sh->waiting_for, "keyboard input") == 0);

    const char* extra_files[] = {
        "longfilename01", "longfilename02", "longfilename03", "longfilename04", "longfilename05"
    };
    for (int i = 0; i < 5; i++) {
        snprintf(cmd_buf, sizeof(cmd_buf), "touch %s", extra_files[i]);
        feed_cmd(cmd_buf);
        pump_ticks(4);
    }

    std::string out_ls_wrap = capture_stdout([]() {
        feed_cmd("ls");
        pump_ticks(6);
    });
    check("ls wraps many filenames across multiple <=60-char lines and terminates cleanly",
          out_ls_wrap.find("\r\x1b[Kalpha  beta  longfilename01  longfilename02  longfilename03\n") != std::string::npos &&
          out_ls_wrap.find("\r\x1b[Klongfilename04  longfilename05\n") != std::string::npos &&
          out_ls_wrap.find("NAME") == std::string::npos &&
          out_ls_wrap.find("blocks used") == std::string::npos &&
          !has_ansi_color(out_ls_wrap) &&
          sh != nullptr && sh->state == P_BLOCKED && strcmp(sh->waiting_for, "keyboard input") == 0);

    std::string out_lsl_many = capture_stdout([]() {
        feed_cmd("ls -l");
        pump_ticks(6);
    });
    check("ls -l with 7 files terminates cleanly with no footer",
          out_lsl_many.find("\r\x1b[KNAME             SIZE   FIRST_BLK\n") != std::string::npos &&
          out_lsl_many.find("\r\x1b[Klongfilename05   0 B    -\n") != std::string::npos &&
          out_lsl_many.find("blocks used") == std::string::npos &&
          !has_ansi_color(out_lsl_many) &&
          sh != nullptr && sh->state == P_BLOCKED && strcmp(sh->waiting_for, "keyboard input") == 0);

    feed_cmd("rm alpha");
    pump_ticks(4);
    feed_cmd("rm beta");
    pump_ticks(4);
    for (int i = 0; i < 5; i++) {
        snprintf(cmd_buf, sizeof(cmd_buf), "rm %s", extra_files[i]);
        feed_cmd(cmd_buf);
        pump_ticks(4);
    }
    fs_stats(&files, &used, &total);
    check("cleanup after ls/ls -l tests leaves 0 files and 0 used blocks", files == 0 && used == 0);

    // 6. Paused Part F + [PAUSED] prompt + typo bug regression
    std::string out_pause = capture_stdout([]() {
        feed_cmd("pause");
    });
    check("pause uses green confirmation and plain solus [PAUSED]> prompt",
          out_pause.find("\x1b[32mpaused (use step [n] or resume)\x1b[0m\nsolus [PAUSED]> ") != std::string::npos &&
          !has_forbidden_ansi_color(out_pause));

    feed_cmd("touch zz");
    check("paused touch blocks shell on reply:fs",
          sh != nullptr && sh->state == P_BLOCKED && strcmp(sh->waiting_for, "reply:fs") == 0);
    check("paused touch wakes fs to READY",
          fs_pcb != nullptr && fs_pcb->state == P_READY);

    // Typo, generic module cmd, and second FS cmd while waiting must NOT clear waiting state
    std::string out_typo = capture_stdout([]() {
        feed_cmd("pss");
    });
    check("unknown command uses red ANSI with plain solus [PAUSED]> prompt",
          out_typo.find("\x1b[31munknown command 'pss' (type help)\x1b[0m\nsolus [PAUSED]> ") != std::string::npos &&
          !has_forbidden_ansi_color(out_typo));
    feed_cmd("echo test");
    feed_cmd("ls");
    check("typo/extra cmd while paused keeps shell waiting on reply:fs",
          sh != nullptr && sh->state == P_BLOCKED && strcmp(sh->waiting_for, "reply:fs") == 0);

    feed_cmd("step 2");
    pump_ticks(2);
    check("step 2 completes touch zz", fs_find("zz") >= 0);
    check("fs returns to BLOCKED after step 2",
          fs_pcb != nullptr && fs_pcb->state == P_BLOCKED &&
          strcmp(fs_pcb->waiting_for, "mailbox message") == 0);
    feed_cmd("resume");

    // 7. Mailbox overflow recovery: ensure shell never deadlocks if replies are dropped
    feed_cmd("pause");
    feed_cmd("fsmap");
    for (int i = 0; i < MBOX_SIZE - 2; i++) {
        Message dummy;
        memset(&dummy, 0, sizeof(dummy));
        dummy.type = USER_MSG;
        ipc_send(fs->pid, 1, dummy);
    }
    feed_cmd("resume");
    pump_ticks(6);
    feed_cmd("touch after_ovf");
    pump_ticks(4);
    check("shell recovers from mailbox overflow and executes next command", fs_find("after_ovf") >= 0);

    // 8. OOM handling on startup + clean restart after kill
    int free_before = mem_free();
    snprintf(cmd_buf, sizeof(cmd_buf), "kill %d", fs->pid);
    feed_cmd(cmd_buf);
    check("kill fs frees 32 kernel blocks", mem_free() == free_before + 32);

    feed_cmd("spawn fill1 50 32");
    int fill1_pid = 0;
    PCB* table = proc_table();
    for (int i = 0; i < MAX_PROCS; i++) {
        if (table[i].in_use && table[i].state != P_EXIT && strcmp(table[i].name, "fill1") == 0) {
            fill1_pid = table[i].pid;
        }
    }
    check("spawn fill1 leaves < 32 blocks free", fill1_pid > 0 && mem_free() < 32);

    feed_cmd("run fs");
    pump_ticks(8);
    check("fs exits cleanly when memory is insufficient",
          !module_running(fs) && proc_find(fs->pid) != nullptr && proc_find(fs->pid)->mem_blocks == 0);

    snprintf(cmd_buf, sizeof(cmd_buf), "kill %d", fill1_pid);
    feed_cmd(cmd_buf);
    feed_cmd("run fs");
    pump_ticks(4);
    check("fs restarts cleanly once memory is available",
          module_running(fs) && proc_find(fs->pid) != nullptr && proc_find(fs->pid)->mem_blocks == 32);
    check("restarted fs formats clean RAM-disk", fs_find("after_ovf") == ERR_NOTFOUND);

    // 9. Demo module: verbatim echo (no ECHO: prefix, preserves case) and count
    std::string out_run_demo = capture_stdout([]() {
        feed_cmd("run demo");
        pump_ticks(4);
    });
    Module* demo = module_find("demo");
    check("demo module started with green confirmation",
          demo != nullptr && module_running(demo) &&
          out_run_demo.find("\x1b[32mmodule 'demo' started as PID ") != std::string::npos &&
          !has_forbidden_ansi_color(out_run_demo));

    std::string out_echo = capture_stdout([]() {
        feed_cmd("echo Hello Solus 123!");
        pump_ticks(4);
    });
    check("echo outputs exact 'Hello Solus 123!' verbatim (no ECHO: prefix, no uppercase, no ANSI color)",
          out_echo.find("\r\x1b[KHello Solus 123!\n") != std::string::npos &&
          out_echo.find("ECHO:") == std::string::npos &&
          out_echo.find("HELLO SOLUS") == std::string::npos &&
          !has_ansi_color(out_echo));

    std::string out_count = capture_stdout([]() {
        feed_cmd("count");
        pump_ticks(4);
    });
    check("count outputs 'handled 1 message(s) so far' without ANSI color",
          out_count.find("\r\x1b[Khandled 1 message(s) so far\n") != std::string::npos &&
          !has_ansi_color(out_count));

    std::string out_echo_bare = capture_stdout([]() {
        feed_cmd("echo");
        pump_ticks(4);
    });
    std::string out_count2 = capture_stdout([]() {
        feed_cmd("count");
        pump_ticks(4);
    });
    check("bare echo returns empty line cleanly and increments handled count",
          out_echo_bare.find("\r\x1b[K\n") != std::string::npos &&
          out_echo_bare.find("ECHO:") == std::string::npos &&
          out_count2.find("\r\x1b[Khandled 3 message(s) so far\n") != std::string::npos &&
          !has_ansi_color(out_echo_bare) &&
          !has_ansi_color(out_count2));

    check("zero forbidden ANSI color codes (yellow/blue/magenta/cyan/gray/bold) in all captured stdout",
          !has_forbidden_ansi_color(g_all_captured));

    printf("\n%s (%d failed)\n",
           g_fail == 0 ? "ALL FS IPC INTEGRATION TESTS PASSED" : "SOME FS IPC TESTS FAILED",
           g_fail);
    return g_fail == 0 ? 0 : 1;
}
