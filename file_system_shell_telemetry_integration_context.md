# Solus OS: File System Shell, Telemetry & Integration Context (`feat/fs-shell-and-ui`)

## 1. Architecture Overview
Solus OS follows a microkernel design where the user shell (`PID 1`) and the file system server (`fs_server`, `PID 2`) run as isolated user-space tasks that communicate strictly via fixed-size IPC `Message` structs (`message.h`). The microkernel never inspects file-system tables or RAM-disk structures directly.

On branch `feat/fs-shell-and-ui`, the user-facing shell interface, observability helpers, demo workloads, and automated IPC tests are complete and verified against a temporary stub (`fs_mock`):
* **`fs_shell.h` / `fs_shell.cpp`**: Parses all file-system shell commands (`touch`, `rm`, `mv`, `open`, `close`, `write`, `cat`, `ls`, `fsmap`, `fsstat`), manages shell blocking (`proc_block`), handles multi-line replies, and executes multi-step `OPEN -> READ/WRITE -> CLOSE` sequences with automatic 63-byte chunking for large payloads.
* **`fs_telemetry.h` / `fs_telemetry.cpp`**: Reusable wrappers around `KERN_TRACE` and `KERN_METRICS` so `fs_server` can log standardized events to the circular trace buffer and update its live status line in `top`.
* **`workload.cpp` & `tests/test_fs_ipc.cpp`**: Adds `fs_busy` and `fs_burst` background workloads for CPU contention/Gantt demos, plus a headless IPC test suite.
* **`fs_mock.h` / `fs_mock.cpp`**: Temporary mock module registered in `module.cpp` so the project compiles and runs end-to-end before `fs_server` is merged.

---

## 2. How to Swap `fs_mock` for `fs_server`
When `fs_server.h` and `fs_server.cpp` are ready to integrate:
1. Register the real server module with the exact name **`"fs"`** and `mem_blocks = 0`.
2. Inside `fs_server`'s first tick, allocate its 8 KB RAM-disk from the kernel memory pool via `kern_mem_alloc(self, 32)` (`32 blocks x 256 B = 8,192 B = 128 FS blocks x 64 B`).
3. In `module.cpp`, replace `#include "fs_mock.h"` and `register_fs_mock();` with `#include "fs_server.h"` and `register_fs_module();`.
4. Delete `fs_mock.h` and `fs_mock.cpp` once `fs_server` is wired in.

---

## 3. IPC Message Contract (`FS_*` Requests & `FS_REPLY`)
Every reply sent by `fs_server` to the shell must set:
* `r.type = FS_REPLY`
* `r.msg_id = req.msg_id`
* `r.status = 0` on success, or a negative error code (`-1` to `-7`) on failure
* `r.payload`: human-readable status or error message (max 63 characters, null-terminated)

| Command | Request `MsgType` | Request Fields Used | Expected `FS_REPLY` Fields |
| :--- | :--- | :--- | :--- |
| `touch <f>` | `FS_CREATE` | `req.name` = filename | `r.arg2 = 0`, `r.payload = "OK: created '<name>'"` |
| `rm <f>` | `FS_DELETE` | `req.name` = filename | `r.arg2 = 0`, `r.payload = "OK: deleted '<name>'"` |
| `mv <o> <n>` | `FS_RENAME` | `req.name` = old, `req.payload` = new | `r.arg2 = 0`, `r.payload = "OK: renamed '<old>' -> '<new>'"` |
| `open <f>` | `FS_OPEN` | `req.name` = filename | **`r.arg1 = fd`**, `r.arg2 = 0`, `r.payload = "OK: opened fd=<fd>"` |
| `close <fd>` | `FS_CLOSE` | `req.arg1` = `fd` | `r.arg2 = 0`, `r.payload = "OK: closed"` |
| `write <f> <text>` | `FS_OPEN` $\rightarrow$ `FS_WRITE` $\rightarrow$ `FS_CLOSE` | `FS_WRITE`: `req.arg1` = `fd`, `req.arg2` = byte count, `req.payload` = data chunk ($\le 63$ B) | `FS_WRITE`: **`r.arg1 = bytes_written`**, `r.arg2 = 0` |
| `cat <f>` | `FS_OPEN` $\rightarrow$ `FS_READ` $\rightarrow$ `FS_CLOSE` | `FS_READ`: `req.arg1` = `fd`, `req.arg2` = max bytes (`63`) | `FS_READ`: **`r.arg1 = bytes_read`**, `r.arg2 = 0`, `r.payload` = data |
| `ls` | `FS_LIST` | `req.arg1 = 0` | One `FS_REPLY` per line; **`r.arg2 = 1`** if more lines follow, **`r.arg2 = 0`** on final line |
| `fsmap` | `FS_MAP` | `req.arg1 = 0` | One `FS_REPLY` per row; **`r.arg2 = 1`** if more rows follow, **`r.arg2 = 0`** on final row |
| `fsstat` | `FS_STAT` | `req.arg1 = 0` | Single summary line in `r.payload`, `r.arg2 = 0` |

### Important Multi-Chunk & Multi-Line Rules
* **Large `write` (> 63 bytes)**: `fs_shell` automatically splits the input string into 63-byte chunks and sends consecutive `FS_WRITE` messages on the same `fd` before sending `FS_CLOSE`. `fs_server` should write/append sequentially using the open-file table's current offset.
* **Large `cat` (> 63 bytes)**: `fs_shell` loops `FS_READ` (`arg2 = 63`) as long as `FS_REPLY` returns `r.arg1 == 63`. Returning `r.arg1 < 63` (or `0` at EOF) signals `fs_shell` to stop reading and send `FS_CLOSE`.
* **Multi-line `ls` and `fsmap`**: `fs_shell` keeps the shell `BLOCKED` and prints each incoming `FS_REPLY` line until it receives a message with `r.arg2 == 0`, at which point it wakes the shell and reprints `solus> `.

---

## 4. Telemetry & Trace API (`#include "fs_telemetry.h"`)
Inside `fs_server.cpp`, call these helpers instead of manually formatting `KERN_TRACE` and `KERN_METRICS` messages:

```cpp
// Updates the FS module status line in `top`:
// Output format: "files 2 blocks 3/128 open fds 1 ops 7 last WRITE"
void fs_telemetry_update_top(PCB& self, int files, int used_blocks, int total_blocks,
                             int open_fds, int ops, const char* last_op);

// Logs standardized events to the shared kernel trace log:
void fs_telemetry_trace_create(PCB& self, const char* name, int first_blk);
void fs_telemetry_trace_delete(PCB& self, const char* name, int freed_blocks);
void fs_telemetry_trace_rename(PCB& self, const char* old_name, const char* new_name);
void fs_telemetry_trace_open(PCB& self, const char* name, int fd);
void fs_telemetry_trace_close(PCB& self, int fd);
void fs_telemetry_trace_rw(PCB& self, bool is_write, int fd, int bytes);
```

---

## 5. Building & Running Automated Tests
* **Main OS binary**:
  ```bash
  g++ -std=c++17 -Wall -Wextra -O2 *.cpp -o solus.exe
  ```
* **Headless FS Shell & IPC Test Suite** (ignored by `makefile` so `main()` does not conflict):
  ```bash
  g++ -std=c++17 -I. tests/test_fs_ipc.cpp kernel.cpp mem.cpp ipc.cpp module.cpp demo_module.cpp fs_mock.cpp fs_telemetry.cpp fs_shell.cpp shell.cpp workload.cpp -o tests/test_fs.exe
  ./tests/test_fs.exe
  ```