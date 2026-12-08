# Solus OS - v0.2

Microkernel OS simulator in C++17 featuring a multi-CPU Round Robin scheduler, fixed-block memory manager, mailbox IPC, pluggable module hook, and an isolated user-space RAM-disk file system (`fs_server`).

## Build and Run

### Windows (MSYS2 UCRT64)
```bash
g++ -std=c++17 -Wall -Wextra -O2 -o solus.exe *.cpp
./solus.exe
```

### Windows (Standalone for PowerShell / Command Prompt)
Build with `-static` so `solus.exe` runs in PowerShell without requiring MSYS2 DLLs on `PATH`:
```powershell
g++ -std=c++17 -Wall -Wextra -O2 -static -o solus.exe *.cpp
.\solus.exe
```

### Linux / macOS
```bash
make
./solus
```

The build must finish with zero warnings and zero errors. All `.cpp` files in the root folder are compiled automatically; test programs live inside `tests/` (each has its own `main()`).

## Files

- `config.h` — named system constants (`TICK_RATE_HZ`, `NUM_CPUS`, `TIME_QUANTUM`, `MEM_BLOCKS`, `MBOX_SIZE`, `GANTT_LEN`, ...)
- `message.h` — frozen IPC `Message` struct and `MsgType` enum
- `platform.*` — Windows vs. POSIX keyboard polling, console ANSI setup, sleep, and monotonic clock
- `kernel.*` — timer tick clock, PCB table, Round Robin scheduler, circular trace log, `proc_block` / `proc_wake`, Gantt history
- `workload.*` — scripted workloads (`WORK n` / `WAIT` / `LOOP`), started with `spawn <script>`
- `mem.*` — fixed-block kernel memory manager (`64 x 256 B`), `mem`
- `ipc.*` — per-process circular mailboxes (`ipc_send` / `ipc_receive`) and kernel calls (`kern_trace`, `kern_metrics`, `kern_mem_alloc`)
- `module.*` — generic module registry and `run <module>` launcher
- `demo_module.*` — example IPC module (verbatim `echo`, `count`)
- `fs_core.*` — RAM-disk storage (`128 x 64 B` blocks), free-block bitmap, FAT next-block links, and directory table
- `fs_files.*` — open-file table (`16` fds), open modes (`RDWR`, `READ`, `WRITE`, `APPEND`), and per-fd offsets
- `fs_server.*` — user-space file system server task (`"fs"`), handles `FS_*` IPC requests and reports telemetry
- `fs_shell.*` — file-system shell commands, multi-chunk `OPEN -> READ/WRITE -> CLOSE` sequences, and green/red `OK:`/`ERR:` response coloring
- `fs_telemetry.*` — `KERN_TRACE` and `KERN_METRICS` wrappers for `fs_server`
- `shell.*` — line editor, command parser, PID 1 shell task, `shell_poll()` reply collector, plain prompt/tables, and green/red command response coloring
- `main.cpp` — simulation loop
- `CHANGELOG.md` — structured history of functional fixes, UI improvements, and verification results
- `BUGS_AND_FIXES.md` — technical root-cause and fix report for all v0.2 bugs and UX defects (defense study guide)
- `TODO.md` — completed validation/UI checklist and remaining pre-defense verification checklist
- `context_Dianne.md`, `context_Sioquim.md`, `file_system_shell_telemetry_integration_context.md`, `DEFENSE_SCRIPT_KINETH.md` — sub-team notes and defense guide

## Commands

- **General:** `help`, `clear`, `time`, `exit`
- **Processes:** `ps`, `ps <pid>`, `top`, `kill <pid>`, `gantt [n]`, `scripts`, `spawn <name> [burst] [blocks]`, `spawn <script>`, `send <pid> <text>`
- **Memory:** `mem`
- **Debug:** `trace [n]`, `trace on|off`, `pause`, `step [n]`, `resume`
- **Modules:** `run [module]` (e.g., `run fs`, `run demo`; `demo` adds `echo <text>` (prints text verbatim), `count`)
- **File System** (start with `run fs` first): `touch <file>`, `rm <file>`, `mv <old> <new>`, `open <file>`, `close <fd>`, `write <file> <text>`, `cat <file>`, `ls [-l]`, `fsmap`, `fsstat`

## Automated Tests

Run from the repository root (outside Solus):

```bash
# 1. RAM-disk core unit tests
g++ -std=c++17 -Wall -Wextra -O2 -o fs_test.exe tests/fs_core_test.cpp fs_core.cpp
./fs_test.exe

# 2. Open-file table unit tests
g++ -std=c++17 -Wall -Wextra -O2 -o files_test.exe tests/test_fs_files.cpp fs_core.cpp fs_files.cpp
./files_test.exe

# 3. End-to-end shell + kernel + IPC + fs_server + UI integration tests
g++ -std=c++17 -Wall -Wextra -O2 -I. tests/test_fs_ipc.cpp kernel.cpp mem.cpp ipc.cpp module.cpp demo_module.cpp fs_core.cpp fs_files.cpp fs_server.cpp fs_telemetry.cpp fs_shell.cpp shell.cpp workload.cpp -o ipc_test.exe
./ipc_test.exe
```

## Change Tracking & Remaining Work

- See [CHANGELOG.md](CHANGELOG.md) for tracked functional fixes, UI/readability improvements, and automated test results.
- See [BUGS_AND_FIXES.md](BUGS_AND_FIXES.md) for step-by-step root-cause analysis, code fixes, and defense study notes for every v0.2 defect.
- See [TODO.md](TODO.md) for completed items and the remaining pre-defense verification checklist.
