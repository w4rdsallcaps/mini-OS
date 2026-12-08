# Solus OS — File System Server & Open-File Table (`fs_server` & `fs_files`)

## 1. Overview & Role

- **Author:** Gabriel Sioquim (CpE 3106 Operating Systems, Group 2 — Solus OS)
- **Owned Files:**
  - `fs_files.h` / `fs_files.cpp` — Open-File Table and File Descriptor (`fd`) layer
  - `fs_server.h` / `fs_server.cpp` — User-level File System Server task (`"fs"`)
  - `tests/test_fs_files.cpp` — Standalone unit test suite for the open-file table layer
- **Scope:** Implements the user-space File System Server (`fs_server`) and Open-File Table (`fs_files`), bridging the microkernel IPC layer (`message.h`, `ipc.h`) and shell frontend (`fs_shell`) with the RAM-disk storage engine (`fs_core`) and observability helpers (`fs_telemetry`).

```text
+------------------+       IPC (FS_* / FS_REPLY)       +-------------------+
|   Shell (PID 1)  | <-------------------------------> | fs_server (PID 2) |
|   (fs_shell)     |       via microkernel mailboxes   |   (fs_step)       |
+------------------+                                   +----+---------+----+
                                                            |         |
                                       +--------------------+         +--------------------+
                                       v                                                   v
                              +-----------------+                                 +------------------+
                              |   fs_files      |                                 |   fs_telemetry   |
                              | (Open-File Tbl) |                                 | (KERN_TRACE /    |
                              +--------+--------+                                 |  KERN_METRICS)   |
                                       |                                          +------------------+
                                       v
                              +-----------------+
                              |    fs_core      |
                              | (RAM-Disk, FAT, |
                              |  Bitmap, Dir)   |
                              +-----------------+
```

---

## 2. Architecture & Microkernel Isolation

Solus OS follows a strict microkernel design: the kernel (`kernel.cpp`, `ipc.cpp`, `mem.cpp`) only manages CPU scheduling, fixed-block memory allocation, and mailbox-based IPC. It never inspects directory entries, open-file tables, or RAM-disk blocks.

- **Isolated User-Space Task:** `fs_server` is registered via `register_fs_module()` under the module name `"fs"` and spawned by `run fs` as a normal user-level process (typically PID 2) with `burst_left = -1` (runs until killed). It never touches kernel tables directly; all kernel interactions happen through `ipc_send`, `ipc_receive`, `kern_mem_alloc`, and `fs_telemetry.h`.
- **Startup Memory Allocation & Initialization:**
  - At registration time, `Module.mem_blocks` is set to `0`.
  - On the first tick of `fs_step(PCB& self)` (detected via `g_inited_pid != self.pid`, which also handles clean restarts), `fs_server` requests `FS_RAMDISK_KBLOCKS = 32` kernel memory blocks via `kern_mem_alloc(self, 32)`.
  - Since `MEM_BLOCK_SIZE = 256` bytes (`config.h`), `32 x 256 B = 8,192 B`, which exactly backs the RAM-disk's `FS_NUM_BLOCKS = 128` blocks x `FS_BLOCK_SIZE = 64` bytes (`fs_core.h`).
  - It then calls `fs_format()`, `fs_files_reset()`, resets the operation counter `g_ops = 0`, logs startup via `kern_trace`, and publishes its initial `top` status line (`last INIT`).
- **Cooperative Step Loop & Idle Blocking:**
  - Each time the Round Robin scheduler dispatches `fs_server`, `fs_step(PCB& self)` calls:
    ```cpp
    Message req;
    if (ipc_receive(self.pid, &req, true) != 1) return;
    ```
  - When the mailbox is empty, `ipc_receive(..., true)` transitions `fs_server` to `P_BLOCKED` (`waiting_for = "mailbox message"`), so the server consumes **zero CPU ticks** while idle.
  - When the shell sends an `FS_*` request via `ipc_send`, the kernel enqueues the message and wakes `fs_server` (`P_BLOCKED -> P_READY`). On its next scheduled tick, `fs_step` dequeues and processes one request, sends the `FS_REPLY` (waking the shell), and updates telemetry.

---

## 3. Data Structures (`fs_files.h`)

The open-file table tracks active file sessions independently of the on-disk directory (`DirEntry` in `fs_core.h`).

### Constants & Open Modes

| Symbol | Value | Description |
| :--- | :---: | :--- |
| `FS_MAX_OPEN` | `16` | Maximum simultaneous open file descriptors (`fd` range `0..15`) |
| `FS_MODE_RDWR` | `0` | Read and write; `offset` starts at `0` (default sent by `fs_shell`) |
| `FS_MODE_READ` | `1` | Read-only; `offset` starts at `0` |
| `FS_MODE_WRITE` | `2` | Write-only; truncates existing content, `offset` starts at `0` (returns `ERR_BUSY` if file is already open) |
| `FS_MODE_APPEND` | `3` | Write-only; `offset` starts at the file's current `DirEntry::size` |

### `OpenFile` Struct

```cpp
struct OpenFile {
    bool in_use;   // true if this fd slot is currently allocated
    int  dir_idx;  // index into fs_core's directory table (0..FS_MAX_FILES-1), or -1
    int  mode;     // one of FS_MODE_RDWR, FS_MODE_READ, FS_MODE_WRITE, FS_MODE_APPEND
    int  offset;   // current byte cursor for sequential fs_read / fs_write
};
```

- **Descriptor-to-Directory Mapping:** A file descriptor `fd` (`0..15`) is an index into `static OpenFile g_open[FS_MAX_OPEN]`. Its `dir_idx` links to a directory entry (`0..31`) in `fs_core`. Multiple fds can reference the same `dir_idx` simultaneously, each maintaining its own independent `offset` and `mode`.
- **Error Handling & File-in-Use Protection:**
  - Error codes come directly from `fs_core.h`: `FS_OK (0)`, `ERR_NOTFOUND (-1)`, `ERR_EXISTS (-2)`, `ERR_NOSPACE (-3)`, `ERR_BADFD (-4)`, `ERR_DIRFULL (-5)`, `ERR_BUSY (-6)`, `ERR_NAME (-7)`.
  - Every `fs_close`, `fs_read`, and `fs_write` validates `fd` bounds (`0 <= fd < FS_MAX_OPEN`) and `in_use` via `slot_for(fd)`, returning `ERR_BADFD` on invalid/closed fds or mode violations (e.g., writing to `FS_MODE_READ` or reading from `FS_MODE_WRITE` / `FS_MODE_APPEND`).
  - `fs_open` returns `ERR_BUSY` when all 16 slots are occupied.
  - Before `fs_delete` or `fs_rename`, `fs_server` calls `fs_is_open(idx)` and rejects the operation with `ERR_BUSY` if any open fd references that file, preventing dangling descriptors from reading/writing freed or reused blocks.

---

## 4. Function Reference (`fs_files.*` & `fs_server.*`)

### Open-File Table (`fs_files.h` / `fs_files.cpp`)

| Function | Signature | Behavior & Return Value |
| :--- | :--- | :--- |
| `fs_files_reset` | `void fs_files_reset()` | Clears all `FS_MAX_OPEN` slots (`in_use = false`, `dir_idx = -1`). Called on startup/format. |
| `fs_open` | `int fs_open(const char* name, int mode)` | Validates `mode`, looks up `name` via `fs_find`, allocates the lowest free `fd` (`0..15`), initializes `offset` (`0` or `e->size` for `FS_MODE_APPEND`). Returns `fd >= 0`, or `ERR_BADFD` / `ERR_NOTFOUND` / `ERR_BUSY`. |
| `fs_close` | `int fs_close(int fd)` | Validates `fd` via `slot_for(fd)` and clears the slot. Returns `FS_OK` or `ERR_BADFD`. |
| `fs_read` | `int fs_read(int fd, char* buf, int max)` | Validates `fd` and read permission, calls `fs_read_at(f->dir_idx, f->offset, buf, max)`, advances `f->offset` by bytes read. Returns bytes read (`0` at EOF) or `ERR_BADFD`. |
| `fs_write` | `int fs_write(int fd, const char* data, int len)` | Validates `fd` and write permission, calls `fs_write_at(f->dir_idx, f->offset, data, len)`, advances `f->offset` by bytes written. Returns bytes written, `ERR_BADFD`, or `ERR_NOSPACE`. |
| `fs_open_count` | `int fs_open_count()` | Returns the number of currently active fds (`0..FS_MAX_OPEN`). |
| `fs_is_open` | `bool fs_is_open(int dir_idx)` | Returns `true` if any active fd references `dir_idx`, else `false`. |

### File System Server (`fs_server.h` / `fs_server.cpp`)

| Function | Role |
| :--- | :--- |
| `register_fs_module()` | Public entry point. Registers `Module{ "fs", "RAM-disk file system (fs_server)", 0, fs_step, nullptr, 0 }` via `module_register`. |
| `fs_step(PCB& self)` | Main task step function. Performs one-time RAM-disk allocation (`kern_mem_alloc(self, 32)`), `fs_format()`, and `fs_files_reset()`; blocks on `ipc_receive`; dispatches one `FS_*` message; increments `g_ops`; updates `top` telemetry. |
| `do_create` / `do_delete` / `do_rename` | Handle `FS_CREATE`, `FS_DELETE`, and `FS_RENAME`. `do_delete` and `do_rename` enforce `fs_is_open` (`ERR_BUSY`). `do_delete` computes `freed_blocks` from `used_blocks()` before and after deletion. |
| `do_open` / `do_close` | Handle `FS_OPEN` (returns `fd` in `r.arg1`) and `FS_CLOSE` (`req.arg1 = fd`). |
| `do_write` / `do_read` | Handle `FS_WRITE` and `FS_READ`, clamping lengths to `FS_CHUNK_MAX` (63 bytes). `do_read` null-terminates `r.payload` and returns `bytes_read` in `r.arg1`. |
| `do_list` / `do_map` / `do_stat` | Handle `FS_LIST` (directory table), `FS_MAP` (4 rows of 32 block states via `fs_block_state`), and `FS_STAT` (single summary line). |
| `send_reply` / `send_error` | Construct and send `FS_REPLY` messages with `type = FS_REPLY`, `src_pid = self.pid`, `dst_pid = req.src_pid`, `msg_id = req.msg_id`, `status`, `arg1`, `arg2`, and null-terminated `payload`. |
| `copy_field` / `err_text` / `report` / `used_blocks` | Internal helpers for safe fixed-buffer copying, human-readable error strings, `top` metrics refresh, and block counting. |

---

## 5. IPC Message Flow & Protocol Mapping

Every reply sent by `fs_server` sets `r.type = FS_REPLY`, `r.src_pid = self.pid`, `r.dst_pid = req.src_pid`, `r.msg_id = req.msg_id`, `r.status = 0` (success) or `ERR_*` (failure), and a null-terminated `r.payload` (max 63 chars). Unknown message types still receive an error `FS_REPLY` (`r.arg2 = 0`) so the shell never hangs.

| Request `MsgType` | Request Fields | `FS_REPLY` Fields (`status == 0`) |
| :--- | :--- | :--- |
| `FS_CREATE` | `req.name` = filename | `arg2 = 0`, `payload = "OK: created '<name>'"` |
| `FS_DELETE` | `req.name` = filename | `arg2 = 0`, `payload = "OK: deleted '<name>'"` |
| `FS_RENAME` | `req.name` = old, `req.payload` = new | `arg2 = 0`, `payload = "OK: renamed '<old>' -> '<new>'"` |
| `FS_OPEN` | `req.name` = filename, `req.arg1` = mode | `arg1 = fd`, `arg2 = 0`, `payload = "OK: opened fd=<fd>"` |
| `FS_CLOSE` | `req.arg1` = `fd` | `arg2 = 0`, `payload = "OK: closed"` |
| `FS_WRITE` | `req.arg1` = `fd`, `req.arg2` = len ($\le 63$), `req.payload` = data | `arg1 = bytes_written`, `arg2 = 0`, `payload = "OK: <n> bytes written"` |
| `FS_READ` | `req.arg1` = `fd`, `req.arg2` = max ($\le 63$) | `arg1 = bytes_read`, `arg2 = 0`, `payload` = data (`'\0'`-terminated) |
| `FS_LIST` | *(none)* | Multi-line: `arg2 = 1` on header & file rows; `arg2 = 0` on final summary line |
| `FS_MAP` | *(none)* | Multi-line: `arg2 = 1` on header & 4 bitmap rows (`0-31`..`96-127`); `arg2 = 0` on final `used X/128 blocks` line |
| `FS_STAT` | *(none)* | `arg2 = 0`, `payload = "files: <f> \| used: <u>/128 \| free: <fr> \| open fds: <o> \| ops: <n>"` |

### Sequence Diagram: `write notes hello`

```text
Shell (PID 1)     Kernel IPC        fs_server (PID 2)     fs_files       fs_core      fs_telemetry
     |                 |                    |                 |             |              |
     |-- FS_OPEN ----->| (wake PID 2)       |                 |             |              |
     | (BLOCKED)       |------------------->|                 |             |              |
     |                 |                    |-- fs_open() --->|             |              |
     |                 |                    |                 |-- fs_find ->|              |
     |                 |                    |<-- fd=0 --------|             |              |
     |                 |                    |-- trace_open / update_top ------------------>|
     |                 |<-- FS_REPLY(fd=0)--|                 |             |              |
     |<-- wake --------|                    |                 |             |              |
     |                 |                    |                 |             |              |
     |-- FS_WRITE ---->| (wake PID 2)       |                 |             |              |
     | (fd=0, len=5,   |------------------->|                 |             |              |
     |  "hello")       |                    |-- fs_write() -->|             |              |
     |                 |                    |                 |-- write_at->| (alloc blk)  |
     |                 |                    |<-- n=5 ---------| (offset+=5) |              |
     |                 |                    |-- trace_rw / update_top -------------------->|
     |                 |<-- FS_REPLY(n=5) --|                 |             |              |
     |<-- wake --------|                    |                 |             |              |
     |                 |                    |                 |             |              |
     |-- FS_CLOSE ---->| (wake PID 2)       |                 |             |              |
     | (fd=0)          |------------------->|                 |             |              |
     |                 |                    |-- fs_close(0) ->| (free slot) |              |
     |                 |                    |-- trace_close / update_top ----------------->|
     |                 |<-- FS_REPLY(OK) ---|                 |             |              |
     |<-- wake --------|                    |-- ipc_receive(block=true) -> BLOCKED         |
```

---

## 6. Observability & Telemetry Integration

`fs_server` integrates with Solus OS's live `top` display and circular `trace` log exclusively through `fs_telemetry.h` (which sends `KERN_METRICS` and `KERN_TRACE` messages to `dst_pid = 0`):

- **Live `top` Status Line:** After initialization (`"INIT"`) and after every handled request, `report()` queries `fs_stats(...)` and `fs_open_count()` and calls:
  ```cpp
  fs_telemetry_update_top(self, files, used, total, fs_open_count(), g_ops, last_op);
  ```
  Producing lines such as: `files 2 blocks 3/128 open fds 1 ops 7 last WRITE`.
- **Standardized Trace Events:** Each successful mutating or I/O operation emits a structured trace entry:
  - `FS_CREATE` -> `fs_telemetry_trace_create(self, name, first_blk)`
  - `FS_DELETE` -> `fs_telemetry_trace_delete(self, name, freed_blocks)`
  - `FS_RENAME` -> `fs_telemetry_trace_rename(self, old_name, new_name)`
  - `FS_OPEN` -> `fs_telemetry_trace_open(self, name, fd)`
  - `FS_CLOSE` -> `fs_telemetry_trace_close(self, fd)`
  - `FS_WRITE` / `FS_READ` -> `fs_telemetry_trace_rw(self, is_write, fd, bytes)`

---

## 7. Verification & Defense Preparation

### Standalone Unit Tests (`tests/test_fs_files.cpp`)

Compiled and run independently of the kernel/shell:
```bash
g++ -std=c++17 -Wall -Wextra -O2 -o tests/test_fs_files.exe tests/test_fs_files.cpp fs_core.cpp fs_files.cpp
./tests/test_fs_files.exe
```

Verified behaviors (45/45 checks passing):
- **Cross-block I/O (> 64 bytes):** Writing an 82-byte string in 63-byte chunks (matching `fs_shell`), verifying 2 blocks allocated, closing, re-opening read-only, reading back in 63-byte chunks until EOF (`0`), and confirming byte-for-byte equality.
- **Descriptor validation:** `ERR_BADFD` on closed fds, negative fds, out-of-range fds (`>= FS_MAX_OPEN`), invalid open modes, writing to `FS_MODE_READ`, and reading from `FS_MODE_APPEND`.
- **Append mode & fd reuse:** `FS_MODE_APPEND` starts at `DirEntry::size`; closing an fd frees its slot for lowest-free reuse.
- **Open-file tracking & capacity:** `fs_is_open(dir_idx)` tracks open state accurately; opening up to `FS_MAX_OPEN` (16) fds succeeds with accurate `fs_open_count()`, and the 17th open returns `ERR_BUSY`.
- **Disk full propagation:** Filling all 128 blocks and verifying the next `fs_write` returns `ERR_NOSPACE`.

### Key Behavioral Takeaways for Defense

- **Multi-block chunking:** Because `Message::payload` is 64 bytes (63 data bytes + `'\0'`), `fs_shell` splits large writes and loops reads. `fs_files` persists the byte `offset` across IPC messages so multi-block files work seamlessly across 64-byte boundaries.
- **`ERR_BUSY` enforcement:** `fs_core` intentionally has no knowledge of open descriptors; `fs_server` guards `FS_DELETE` and `FS_RENAME` with `fs_is_open(idx)` so active fds are never invalidated mid-operation.
- **Event-driven scheduling:** `fs_server` stays `BLOCKED` on `ipc_receive` until a message arrives, wakes to `READY`, processes one request per step, replies to wake the shell, and returns to `BLOCKED` when its mailbox drains.
