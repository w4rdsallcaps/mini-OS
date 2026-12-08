# Solus OS v0.2 - Validation and Improvement TODO

Reference documents:
- `../Solus_OS_Quick_Reference.pdf` (command spec, Parts A-G demo script, live-change questions)
- `CHANGELOG.md`, `context_Dianne.md`, `context_Sioquim.md`, `file_system_shell_telemetry_integration_context.md`, `DEFENSE_SCRIPT_KINETH.md`

## Major Functional Fixes (Completed)

- [x] Fix multi-block `cat` output erasure (`fs_shell.cpp`): only emit `\r\x1b[K` before the first chunk so multi-chunk reads (`> 63` bytes) display the complete file contents intact.
- [x] Fix `write <file> <text>` replacement semantics (`fs_core.*`, `fs_files.cpp`, `fs_shell.cpp`): add `fs_truncate()`, truncate existing content and free extra blocks when opening in `FS_MODE_WRITE`, reject `FS_MODE_WRITE` with `ERR_BUSY` if the file is open, and pass `FS_MODE_WRITE` / `FS_MODE_READ` from `fs_shell`.
- [x] Preserve pending reply state on non-FS commands/typos (`fs_shell.cpp`): stop clearing `out_waiting` before verifying `is_fs_command()`, reject overlapping FS commands while waiting, and check follow-up `send_fs_msg` failures inside `fs_shell_on_reply`.
- [x] Prevent shell deadlock on mailbox overflow (`shell.cpp`): detect when the target module has returned to `BLOCKED` with empty mailboxes while `g_waiting` is still set, recover cleanly, and wake the shell.
- [x] Handle OOM startup failure and derive RAM-disk block count (`fs_server.cpp`): compute `FS_RAMDISK_KBLOCKS` from `FS_NUM_BLOCKS`, `FS_BLOCK_SIZE`, and `MEM_BLOCK_SIZE`, and exit cleanly if `kern_mem_alloc` fails.
- [x] Restore and expand automated tests (`tests/fs_core_test.cpp`, `tests/test_fs_files.cpp`, `tests/test_fs_ipc.cpp`): cover `fs_truncate`, `FS_MODE_WRITE` truncation, multi-block `cat`, paused typo regression, mailbox overflow recovery, and OOM restart.

## Console UI & Readability Improvements (Completed)

- [x] Console color policy (`shell.cpp`, `fs_shell.cpp`): plain monochrome prompt (`solus> `, `solus [PAUSED]> `), boot banner, tables, snapshots, and raw `cat` output (zero `ui.h`/`ui.cpp`); apply minimal Linux-style green (`\x1b[32m`) for command success responses and red (`\x1b[31m`) for error/usage responses only.
- [x] Show `[PAUSED]` directly in the interactive prompt (`solus [PAUSED]> `) when the scheduler is paused, and clarify the startup hint.
- [x] Clean up `help` formatting: remove the empty `module fs commands:` line, list `scripts` explicitly, and show concrete examples (e.g., `kill <pid> (e.g. kill 2)`).
- [x] Align `gantt` default tick count with the PDF reference (`20` ticks default, up to `GANTT_LEN = 60`), add tick labels on the ruler, and display `(all idle)` when no process ran.
- [x] Improve snapshot readability: display `-` instead of `-1` for idle CPU in `ps <pid>`, handle singular `CPU` when `NUM_CPUS == 1`, and show byte totals alongside block counts in `fsmap` and `top`.

## Pre-Defense Verification Checklist (Pending)

- [ ] Walk through the full demo script (Parts A-G in `../Solus_OS_Quick_Reference.pdf`) in an interactive console window.
- [ ] Verify live-change scenarios in `config.h` and `fs_core.h` (`NUM_CPUS = 1`, `TIME_QUANTUM = 1 / 6`, `TICK_RATE_HZ = 20`, smaller `MEM_BLOCKS`, smaller `MBOX_SIZE`, smaller `FS_BLOCK_SIZE`).
- [ ] Run a fresh build and execute all three test suites (`fs_core_test`, `test_fs_files`, `test_fs_ipc`) with `-Wall -Wextra -O2` and zero warnings before packaging the final submission.
