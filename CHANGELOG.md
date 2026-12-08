# Changelog

All notable changes to Solus OS (`mini-OS`) are documented in this file.

Status markers: `[PASS]` verified, `[FAIL]` failed, `[NOTE]` informational.

---

## [v0.2 - Validation & UI Overhaul] - 2026-12-08

### Fixed
- **Multi-block `cat` output erasure (`fs_shell.cpp`):** Emit `\r\x1b[K` only before the first chunk (`g_seq_total == 0`) and flush `stdout` after each chunk so multi-chunk reads (`> 63` bytes) display complete file contents intact without earlier chunks being overwritten.
- **`write <file> <text>` replacement semantics (`fs_core.h`, `fs_core.cpp`, `fs_files.cpp`, `fs_shell.cpp`):**
  - Added `fs_truncate(int dir_idx)` to free a file's block chain and reset `first_block = -1` and `size = 0` while preserving its directory entry.
  - Updated `fs_open()` so `FS_MODE_WRITE` rejects already-open files with `ERR_BUSY` (`fs_is_open(idx)`) and truncates closed files via `fs_truncate(idx)` before writing.
  - Updated `fs_shell.cpp` to pass explicit open modes (`OPEN_MODE_WRITE` for `write`, `OPEN_MODE_READ` for `cat`, `OPEN_MODE_RDWR` for `open`) and accept both space and tab delimiters after the filename in `write`.
- **Paused command typo & pending-reply state corruption (`fs_shell.cpp`):**
  - Preserved `out_waiting` when `fs_shell_try_execute()` receives a non-FS command or typo, preventing loss of pending reply tracking while the scheduler is paused.
  - Added an active-wait guard (`out_waiting`) rejecting overlapping FS commands with `shell is still waiting for the previous reply`.
  - Added `block_shell_for_fs()` and checked return values of follow-up `send_fs_msg` / `send_next_write_chunk` calls inside `fs_shell_on_reply()`, aborting cleanly on mailbox-full errors and re-blocking the shell on `reply:fs` across multi-step `OPEN -> READ/WRITE -> CLOSE` sequences.
- **Shell deadlock on mailbox overflow (`shell.cpp`):** Updated `shell_poll()` to detect when the target module has returned to `P_BLOCKED` with empty mailboxes on both sides while `g_waiting` is still set, printing `[shell] reply truncated (mailbox full)`, aborting active FS sequences (`fs_shell_abort()`), and waking the shell (`proc_wake`).
- **`fs_server` OOM startup handling (`fs_server.cpp`):** Checked `kern_mem_alloc(self, FS_RAMDISK_KBLOCKS) != 0` on startup; when kernel memory is insufficient, emit trace and metrics diagnostics (`fs init failed: need <N> free memory block(s)`), set `self.burst_left = 0`, and exit cleanly instead of running without allocated blocks.

### Added
- **`fs_truncate(int dir_idx)` API (`fs_core.h`, `fs_core.cpp`):** Core RAM-disk primitive for truncating existing files to zero length and reclaiming allocated data blocks.

### Changed
- **Dynamic RAM-disk kernel block calculation (`fs_server.cpp`):** Replaced hardcoded `FS_RAMDISK_KBLOCKS = 32` with `(FS_NUM_BLOCKS * FS_BLOCK_SIZE + MEM_BLOCK_SIZE - 1) / MEM_BLOCK_SIZE` (via `config.h`) and parameterized the startup trace message with `FS_NUM_BLOCKS` and `FS_BLOCK_SIZE`.
- **Minimal Linux-style status coloring (`shell.cpp`, `fs_shell.cpp`):** Kept the interactive prompt (`solus> ` and `solus [PAUSED]> `), boot banner, `help`, `time`, `ps`, `ps <pid>`, `top`, `scripts`, `gantt`, `mem`, `trace`, `ls` / `ls -l`, `fsmap`, `fsstat`, `cat` file output, `run` module listing, and `MOD_REPLY` lines 100% plain monochrome text (no `ui.h`/`ui.cpp`, and zero ANSI color escapes in `kernel.cpp`, `mem.cpp`, or `fs_server.cpp`). Added local `CLR_OK` (`\x1b[32m` green), `CLR_ERR` (`\x1b[31m` red), and `CLR_RST` (`\x1b[0m`) constants solely for command success responses (`OK:`, `spawned PID`, `sent to PID`, `killed PID`, `module '...' started`, `paused`, `resumed`, `stepping`, `trace on`/`off`) and error/usage/guard responses (`ERR:`, `unknown command`, `usage:`, validation and IPC errors).
- **Interactive prompt & startup banner (`shell.cpp`):** Unified `prompt()` and `shell_poll()` prompt reprint via `print_prompt()` to show `solus [PAUSED]> ` when `g_paused` is true and `solus> ` otherwise; updated `shell_init()` banner to include `Type 'help' for commands, 'run fs' to start the file system.`.
- **Reorganized `help` output (`shell.cpp`):** Grouped commands under aligned category labels (`General`, `Processes`, `Memory`, `Debug`, `Modules`, `File Sys`), explicitly listed `scripts` and concrete `kill <pid> (e.g. kill 2)` usage, and omitted empty per-module `commands:` lines (removing the blank `module fs commands:` line while preserving `demo` commands).
- **Process & system snapshots (`shell.cpp`):**
  - Displayed `CPU          : -` instead of `-1` in `cmd_ps_one()` when `p->cpu < 0`.
  - Handled singular `1 CPU` when `NUM_CPUS == 1` (`%d CPU%s`) and added byte totals `(%d/%d B)` to the `top` Memory summary line.
  - Changed `gantt` default tick count from `GANTT_LEN` (`60`) to `20` (clamped by `GANTT_LEN`) to match `Solus_OS_Quick_Reference.pdf`.
- **Readable Gantt chart (`kernel.cpp`):** Updated `gantt_print(int n)` with a plain-text tick-number ruler aligned directly above `|` marks (printing decimal ticks at `t % 10 == 0` without label overlap), exact 1-column-per-tick `CPU%d  ` rows, and `Legend: (all idle)` when `nseen == 0` or `%c=%s(PID %d)` entries.
- **FS map byte totals (`fs_server.cpp`):** Updated `do_map` summary line to plain-text `used <used>/<total> blocks (<used_B>/<total_B> B)` (max 33 chars at `128/128`, zero ANSI escapes inside IPC `Message::payload`).
- **Linux-style `ls` and `ls -l` (`fs_server.cpp`, `fs_shell.cpp`, `shell.cpp`):**
  - Updated `do_list()` so plain `ls` (`FS_LIST`, `arg1 = 0`) packs active filenames separated by two spaces (`"  "`) into plain-text lines up to 60 characters each, with no `NAME  SIZE  FIRST_BLK` header and no block-usage summary footer below it.
  - Added `ls -l` (`FS_LIST`, `arg1 = 1`) for the tabular long listing (`NAME             SIZE   FIRST_BLK` header and file rows), also omitting the summary footer line below the rows.
  - Returned a single empty-payload `FS_REPLY` (`status = 0`, `arg2 = 0`, `payload = ""`) when 0 files exist; updated `fs_shell_on_reply()` to suppress printing empty non-error replies so an empty directory returns directly to the prompt like Linux.
  - Updated `ls` argument validation in `fs_shell_try_execute()` to print red `usage: ls [-l]` on invalid arguments and updated `cmd_help()` in `shell.cpp` to show `ls [-l]`.
- **Verbatim `echo` output (`demo_module.cpp`):** Removed the `ECHO: ` prefix and `toupper()` case conversion in `demo_step()` so `echo <text>` skips leading spaces/tabs after `echo` and echoes the remaining characters verbatim; removed unused `#include <cctype>`.

### Tests
- **Expanded `tests/fs_core_test.cpp`:** Added unit tests for `fs_truncate()` covering multi-block reclamation, size/first-block reset, post-truncate writeability, and `ERR_NOTFOUND` on invalid directory indices.
- **Expanded `tests/test_fs_files.cpp`:** Added unit tests for `FS_MODE_WRITE` verifying `ERR_BUSY` protection on already-open files, size preservation on rejected opens, truncation/block release on closed files, and post-truncate write/readback.
- **Added and expanded `tests/test_fs_ipc.cpp`:** End-to-end integration suite covering `run fs` startup and 32-block allocation, `touch`/`write`/`cat` (single and 100-byte multi-block raw output), overwrite truncation, `mv`/open-file `ERR_BUSY` guards/`close`/`rm`, paused Part F typo/overlapping-command regression, mailbox-overflow recovery, OOM startup exit + clean restart (with `NUM_CPUS == 1` parity), and console readability/status-color checks (`gantt` default 20 ticks + tick ruler + `Legend: (all idle)` + busy PID legend, `ps 1` `-` CPU display, clean `help`, `fsmap` byte totals, `top` CPU/memory byte totals, `mem` output, plain `solus> ` / `solus [PAUSED]> ` prompts and raw `cat` output with zero ANSI color, green `\x1b[32m` on success responses, red `\x1b[31m` on error responses, and zero cyan/yellow/magenta/gray/bold ANSI escapes).

### Documentation
- **Updated `context_Sioquim.md`:** Documented `FS_MODE_WRITE` truncation behavior and `ERR_BUSY` guard when opening an already-open file.
- **Updated `README.md`:** Added standalone `-static` Windows build instructions, `CHANGELOG.md` in the file inventory, updated automated test commands, documented `ls [-l]` and verbatim `echo` in the `demo` module, and linked `CHANGELOG.md` and `TODO.md`.
- **Added and updated `TODO.md`:** Tracked completed functional fixes and console UI/readability items (`[x]`), documented the minimal Linux-style green/red command-response coloring policy (plain monochrome prompt/tables, zero `ui.h`/`ui.cpp`), and preserved the pre-defense interactive verification checklist (`[ ]`).
- **Added `BUGS_AND_FIXES.md`:** Documented step-by-step technical root causes, before/after code fixes, test verification, and OS defense quick-study notes for all `[CRITICAL]`, `[HIGH]`, `[MEDIUM]`, and `[LOW]` defects resolved in v0.2.
- **Added `CHANGELOG.md`:** Established structured change tracking for the v0.2 validation and readability pass.

---

## [v0.2.0] - Baseline (`554d99c`)

- Microkernel OS simulator in C++17 with multi-CPU Round Robin scheduler, fixed-block kernel memory manager (`64 x 256 B`), circular mailbox IPC, pluggable module registry (`demo`, `fs`), and user-space RAM-disk file system (`fs_core`, `fs_files`, `fs_server`, `fs_shell`, `fs_telemetry`).
