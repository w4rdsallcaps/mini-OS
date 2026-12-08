# Solus OS v0.2 - Bugs, Root Causes, and Fixes

Technical root-cause and resolution report covering every functional defect and UX mismatch discovered and fixed during the Solus OS (`mini-OS`) v0.2 validation pass (baseline commit `554d99c`). Organized for engineering review and OS defense preparation.

Severity and status markers: `[CRITICAL]`, `[HIGH]`, `[MEDIUM]`, `[LOW]`, `[PASS]`.

---

## Summary Table

| # | Severity | Area / Files | Root Issue | Status |
|---|---|---|---|---|
| 1 | `[CRITICAL]` | `fs_shell.cpp` | Multi-block `cat` overwrites the first 63 bytes on screen | `[PASS]` |
| 2 | `[CRITICAL]` | `fs_core.h`, `fs_core.cpp`, `fs_files.cpp`, `fs_shell.cpp` | `write <file> <text>` fails to truncate old contents and leaks trailing blocks | `[PASS]` |
| 3 | `[CRITICAL]` | `fs_shell.cpp`, `shell.cpp` | Non-FS commands or typos while paused clobber `g_waiting` and drop IPC replies | `[PASS]` |
| 4 | `[HIGH]` | `shell.cpp`, `ipc.cpp` | Mailbox overflow dropping final `arg2 == 0` reply permanently deadlocks shell | `[PASS]` |
| 5 | `[MEDIUM]` | `fs_server.cpp` | `fs_server` ignores `kern_mem_alloc` OOM failure and hardcodes RAM-disk constants | `[PASS]` |
| 6 | `[LOW]` | `shell.cpp`, `kernel.cpp`, `fs_server.cpp`, `fs_shell.cpp`, `demo_module.cpp` | Console UX and specification mismatches (`gantt`, `ps`, `top`, `help`, `ls`/`ls -l`, `echo`, prompt/status colors) | `[PASS]` |

---

## 1. Multi-Block `cat` Erases the First 63 Bytes

- **Severity:** `[CRITICAL]`
- **Affected Files & Functions:**
  - `fs_shell.cpp`: `fs_shell_on_reply()` (`SEQ_CAT`, `g_seq_step == 2`, `CHUNK_MAX = 63`)

### Observed Symptom
Running `cat <file>` on any file larger than 63 bytes (for example, a 100-byte file spanning two 64-byte RAM-disk blocks) displayed only the final chunk (bytes 63..99) while the first 63 bytes vanished from the terminal line.

### Technical Root Cause (Step-by-Step Mechanism)
1. IPC `Message::payload` is 64 bytes (`char payload[64]`), so `fs_shell.cpp` reads files in `CHUNK_MAX = 63` byte chunks (`sizeof(Message::payload) - 1`).
2. Before the fix, `fs_shell_on_reply()` printed every incoming `FS_READ` chunk with a leading `\r\x1b[K` sequence:
   ```cpp
   // Before (baseline 554d99c, fs_shell.cpp)
   if (m.arg1 > 0) {
       printf("\r\x1b[K%.*s", m.arg1, m.payload);
       g_seq_total += m.arg1;
   }
   ```
3. `\r` moves the terminal cursor back to column 0 of the current line, and `\x1b[K` (ANSI Erase in Line) clears everything from the cursor to the end of that line. That sequence is intended to erase the `solus> ` prompt printed by `shell_feed('\n')` once before output starts.
4. For a 100-byte file:
   - Chunk 1 (`m.arg1 == 63`) printed `\r\x1b[K` + bytes `0..62` without a trailing newline, then saw `m.arg1 == CHUNK_MAX` and sent a second `FS_READ`.
   - Chunk 2 (`m.arg1 == 37`) arrived on the same terminal line, executed `\r\x1b[K` again, returned to column 0, **erased bytes `0..62`**, and printed only bytes `63..99` followed by `\n`.
5. In addition, `stdout` was not flushed between chunks, leaving partial output buffered across ticks on non-interactive or line-buffered streams.

### How We Fixed It
Emit `\r\x1b[K` **only before the very first chunk** (`g_seq_total == 0`), stream each chunk with `printf("%.*s", ...)`, and flush `stdout` immediately:

```cpp
// After (fs_shell.cpp::fs_shell_on_reply)
if (m.arg1 > 0) {
    if (g_seq_total == 0) printf("\r\x1b[K");
    printf("%.*s", m.arg1, m.payload);
    fflush(stdout);
    g_seq_total += m.arg1;
}
```

### How It Is Verified (Tests)
- `tests/test_fs_ipc.cpp`: Writes a 100-byte alphanumeric string to `alpha` (spanning 2 blocks), runs `cat alpha`, captures `stdout`, and asserts the exact 100-character raw string appears intact with zero ANSI color escapes and `fs_open_count() == 0`.
- `tests/test_fs_files.cpp`: Verifies chunked 63-byte `fs_read()` across an 82-byte multi-block file matches the original payload byte-for-byte.

---

## 2. `write <file> <text>` Fails to Replace Old Contents and Leaks Trailing Bytes/Blocks

- **Severity:** `[CRITICAL]`
- **Affected Files & Functions:**
  - `fs_core.h`, `fs_core.cpp`: `fs_truncate()`, `fs_write_at()`, `free_chain()`
  - `fs_files.h`, `fs_files.cpp`: `fs_open()`, `fs_is_open()`
  - `fs_shell.cpp`: `fs_shell_try_execute()` (`OPEN_MODE_RDWR`, `OPEN_MODE_READ`, `OPEN_MODE_WRITE`)

### Observed Symptom
Overwriting a 100-byte (2-block) file with shorter text (e.g., `write alpha hi`) left the file size at `100 B`, kept both RAM-disk blocks allocated, and produced corrupted output (`hi23456789...`) instead of `hi`.

### Technical Root Cause (Step-by-Step Mechanism)
1. In the baseline shell, `write` and `cat` both sent raw mode `0` (`FS_MODE_RDWR`) in `FS_OPEN`:
   ```cpp
   // Before (baseline 554d99c, fs_shell.cpp)
   sent = send_fs_msg(g_fs_pid, FS_OPEN, 0, 0, a[1].c_str(), nullptr);
   ```
2. `fs_open()` in `fs_files.cpp` simply set `offset = 0` and never truncated existing data, even when opened with `FS_MODE_WRITE` (`2`).
3. `fs_write_at()` in `fs_core.cpp` only extends `e.size` when writing past the current end of file:
   ```cpp
   if (offset + written > e.size) e.size = offset + written;
   ```
   It never shrinks `e.size` and never calls `free_chain()` on obsolete tail blocks in `g_next` / `g_used`.
4. Writing 2 bytes at offset `0` therefore overwrote bytes `0..1` of block 0, left stale bytes `2..99` readable, and leaked block 1 until the file was deleted.
5. Additionally, `write` in `fs_shell.cpp` only skipped `' '` (ignoring `'\t'`) between `<file>` and `<text>`, and truncating a file that already had an active open descriptor from `open <file>` would corrupt that open descriptor's `offset` and FAT chain.

### How We Fixed It
1. **Added `fs_truncate(int dir_idx)` (`fs_core.h`, `fs_core.cpp`):** Frees the file's entire FAT block chain via `free_chain()`, sets `first_block = -1`, and resets `size = 0` while preserving the directory entry:
   ```cpp
   int fs_truncate(int dir_idx) {
       if (dir_idx < 0 || dir_idx >= FS_MAX_FILES || !g_dir[dir_idx].in_use) return ERR_NOTFOUND;
       free_chain(g_dir[dir_idx].first_block);
       g_dir[dir_idx].first_block = -1;
       g_dir[dir_idx].size = 0;
       return FS_OK;
   }
   ```
2. **Enforced open-file guard and truncation in `fs_open()` (`fs_files.cpp`):** Before allocating a descriptor, `FS_MODE_WRITE` rejects already-open files with `ERR_BUSY`. Only after a free `g_open[fd]` slot is confirmed does `FS_MODE_WRITE` call `fs_truncate(idx)` (preventing data loss if the open-file table is full):
   ```cpp
   if (mode == FS_MODE_WRITE && fs_is_open(idx)) return ERR_BUSY;

   for (int fd = 0; fd < FS_MAX_OPEN; fd++) {
       if (!g_open[fd].in_use) {
           if (mode == FS_MODE_WRITE) fs_truncate(idx);
           ...
   ```
3. **Passed explicit open modes in `fs_shell.cpp`:** Added named constants `OPEN_MODE_RDWR = 0`, `OPEN_MODE_READ = 1`, `OPEN_MODE_WRITE = 2`; `write` opens with `OPEN_MODE_WRITE`, `cat` with `OPEN_MODE_READ`, and `open` with `OPEN_MODE_RDWR`. Also updated `write` parsing to skip both `' '` and `'\t'`.

### How It Is Verified (Tests)
- `tests/fs_core_test.cpp`: Verifies `fs_truncate()` reclaims 2 blocks on a 100-byte file, resets `size == 0` and `first_block == -1`, keeps the file writable, and returns `ERR_NOTFOUND` for `-1`.
- `tests/test_fs_files.cpp`: Verifies `FS_MODE_WRITE` returns `ERR_BUSY` without altering file size while an fd is open, truncates a closed multi-block file to `size == 0` / `first_block == -1`, and reads back exact replacement bytes (`"hi"`).
- `tests/test_fs_ipc.cpp`: Overwrites 100-byte `alpha` via `write alpha hi` and confirms `size == 2`, `used == 1`, and readback `"hi"`; also confirms `write beta blocked` is rejected while `open beta` holds fd 0.

---

## 3. Non-FS Commands or Typos While Paused Silently Drop Pending IPC Replies

- **Severity:** `[CRITICAL]`
- **Affected Files & Functions:**
  - `fs_shell.cpp`: `fs_shell_try_execute()`, `fs_shell_on_reply()`, `block_shell_for_fs()`, `send_next_write_chunk()`
  - `shell.cpp`: `execute()`, `shell_poll()` (`g_waiting`)

### Observed Symptom
During single-step debugging (`pause`, then `touch zz`), typing any non-FS command or typo (such as `pss` or `echo test`) before `step 2` caused the pending `OK: created 'zz'` reply to vanish silently when `fs` later executed, leaving stale `FS_REPLY` messages trapped in PID 1's mailbox. Similarly, typing a second FS command while waiting overwrote the active FS state machine, and multi-step `write`/`cat` could lose its `reply:fs` blocked state or hang if a follow-up IPC send failed.

### Technical Root Cause (Step-by-Step Mechanism)
1. In `shell.cpp::execute()`, `fs_shell_try_execute(a, line, g_waiting, g_wait_pid)` is called on every command that is not a built-in kernel command (including typos and `demo` module commands).
2. The baseline first line of `fs_shell_try_execute()` unconditionally cleared `out_waiting` (`g_waiting`) **before** checking whether the command was even an FS command:
   ```cpp
   // Before (baseline 554d99c, fs_shell.cpp)
   bool fs_shell_try_execute(const std::vector<std::string>& a,
                             const std::string& line,
                             bool& out_waiting,
                             int& out_wait_pid) {
       out_waiting = false;
       if (a.empty() || !is_fs_command(a[0])) return false;
   ```
3. Trace of the failure under `pause`:
   - `touch zz` queues `FS_CREATE` in `fs`'s mailbox, sets `g_waiting = true`, and blocks PID 1 on `"reply:fs"`.
   - User types `pss` (typo). `shell_feed('\n')` calls `execute("pss")` -> `fs_shell_try_execute()` executes `out_waiting = false;` and returns `false` -> `shell.cpp` prints `unknown command 'pss'`.
   - User runs `step 2`. `fs` creates `zz` and sends `FS_REPLY` to PID 1's mailbox.
   - `shell_poll()` begins with `if (!g_waiting) return;`. Because `g_waiting` was clobbered to `false`, PID 1 **never drains the reply** from its mailbox.
4. Two companion flaws existed in `fs_shell.cpp`:
   - `fs_shell_try_execute()` had no `if (out_waiting)` guard, so a second FS command while waiting called `fs_shell_abort()` and clobbered an in-flight `write`/`cat` sequence.
   - In `fs_shell_on_reply()`, follow-up `send_fs_msg()` and `send_next_write_chunk()` calls ignored boolean send failures (mailbox full) and did not re-block PID 1 on `"reply:fs"` after `ipc_send()` woke PID 1 on step 1/2 replies.

### How We Fixed It
1. **Removed `out_waiting = false;` and added an active-wait guard in `fs_shell_try_execute()`:**
   ```cpp
   if (a.empty() || !is_fs_command(a[0])) return false;
   ...
   if (out_waiting) {
       printf("%sshell is still waiting for the previous reply%s\n", CLR_ERR, CLR_RST);
       return true;
   }
   ```
2. **Added `block_shell_for_fs()` and checked every follow-up IPC send:**
   - Made `send_next_write_chunk()` return `bool` and advance `g_seq_offset` only when `send_fs_msg()` succeeds.
   - Checked every follow-up `FS_READ`, `FS_WRITE`, and `FS_CLOSE` call in `fs_shell_on_reply()`; on success, call `block_shell_for_fs()` (`proc_block(sh, "reply:fs")`); on mailbox-full failure, print an error, call `fs_shell_abort()`, and clear `still_waiting = false`.

### How It Is Verified (Tests)
- `tests/test_fs_ipc.cpp` (Section 6): Enters `pause`, issues `touch zz`, verifies PID 1 is `P_BLOCKED` on `"reply:fs"` and `fs` is `P_READY`, then runs `pss`, `echo test`, and `ls` while paused, asserts PID 1 remains `P_BLOCKED` on `"reply:fs"`, and confirms `step 2` completes `touch zz` and returns `fs` to `P_BLOCKED` (`"mailbox message"`).

---

## 4. Shell Permanent Deadlock When `MBOX_SIZE` Overflows on Multi-Line Replies

- **Severity:** `[HIGH]`
- **Affected Files & Functions:**
  - `shell.cpp`: `shell_poll()`
  - `ipc.cpp`: `ipc_send()`
  - `config.h`: `MBOX_SIZE = 40`

### Observed Symptom
If PID 1's mailbox filled up during a multi-line reply burst (`fsmap`, `ls`, or `ls -l`), the shell became permanently wedged in the waiting state, rejecting every subsequent FS or module command with `shell is still waiting for the previous reply` until Solus was restarted.

### Technical Root Cause (Step-by-Step Mechanism)
1. Multi-line `fs_server` handlers (`do_list()`, `do_map()`) emit multiple `FS_REPLY` messages synchronously inside a single `fs_step()` tick, marking intermediate lines with `arg2 = 1` and the final terminating line with `arg2 = 0`.
2. In `ipc.cpp::ipc_send()`, each process has a fixed circular mailbox of capacity `MBOX_SIZE = 40`. When `b.count == MBOX_SIZE`, `ipc_send()` logs `DROPPED (mailbox full)` and returns `IPC_ERR_FULL`.
3. If the final `arg2 == 0` reply is dropped:
   - `shell_poll()` drains the earlier `arg2 == 1` replies from PID 1's mailbox, so `fs_shell_on_reply()` never clears `g_waiting`.
   - On the next tick, `fs_server` has no more requests in its own mailbox and calls `ipc_receive(self.pid, &req, true)`, transitioning to `P_BLOCKED` (`"mailbox message"`).
   - Now `g_waiting == true`, `mp->state == P_BLOCKED`, `mp->mailbox_len == 0`, and `sh->mailbox_len == 0`.
4. Baseline `shell_poll()` only checked whether the target process exited (`!mp || mp->state == P_EXIT`), so it waited forever for a reply that would never arrive.

### How We Fixed It
Added an idle-peer truncation detector in `shell.cpp::shell_poll()` right after the `P_EXIT` check:

```cpp
// After (shell.cpp::shell_poll)
} else if (mp->state == P_BLOCKED && mp->mailbox_len == 0 && (!sh || sh->mailbox_len == 0)) {
    printf("\r\x1b[K%s[shell] reply truncated (mailbox full)%s\n", CLR_ERR, CLR_RST);
    fs_shell_abort();
    g_waiting = false;
    printed = true;
    if (sh) proc_wake(sh, "reply truncated");
}
```

Because `shell_poll()` runs after draining all queued replies from `sh`, observing both mailboxes empty while the server is already `P_BLOCKED` waiting for new requests proves no reply is in flight; aborting the sequence, clearing `g_waiting`, and waking PID 1 guarantees liveness.

### How It Is Verified (Tests)
- `tests/test_fs_ipc.cpp` (Section 7): Pauses the scheduler, issues `fsmap`, fills PID 1's mailbox with `MBOX_SIZE - 2` dummy `USER_MSG` messages so `do_map()` overflows PID 1's mailbox and drops its terminating `arg2 == 0` reply, resumes, pumps ticks, and asserts the shell recovers cleanly and executes `touch after_ovf`.

---

## 5. `fs_server` Ignores `kern_mem_alloc` OOM Failure and Hardcodes RAM-Disk Constants

- **Severity:** `[MEDIUM]`
- **Affected Files & Functions:**
  - `fs_server.cpp`: `FS_RAMDISK_KBLOCKS`, `fs_step()`
  - `config.h`: `MEM_BLOCK_SIZE = 256`
  - `fs_core.h`: `FS_NUM_BLOCKS = 128`, `FS_BLOCK_SIZE = 64`
  - `kernel.cpp`: `schedule_cpu()`

### Observed Symptom
1. Starting `run fs` when fewer than 32 kernel memory blocks were free still left the `fs` module running and serving files even though `mem` and `ps` showed it holding `0` memory blocks.
2. Changing `FS_NUM_BLOCKS`, `FS_BLOCK_SIZE`, or `MEM_BLOCK_SIZE` (a common live defense test noted in `config.h`) caused `fs_server` to request the wrong kernel block count (`32`) and log a misleading hardcoded startup string (`128 blocks x 64 B`).

### Technical Root Cause (Step-by-Step Mechanism)
1. Baseline `fs_server.cpp` hardcoded the block calculation and ignored allocation failure:
   ```cpp
   // Before (baseline 554d99c, fs_server.cpp)
   static const int FS_RAMDISK_KBLOCKS = 32;
   ...
   int r = kern_mem_alloc(self, FS_RAMDISK_KBLOCKS);
   fs_format();
   fs_files_reset();
   g_ops = 0;
   kern_trace(self, r == 0 ? "fs started: RAM-disk 128 blocks x 64 B ready"
                           : "fs started: RAM-disk memory request failed");
   ```
2. `mem_alloc()` uses all-or-nothing allocation and returns `-1` when insufficient blocks are free. Because `fs_step()` ignored `r != 0` and did not terminate the process (`burst_left` stayed `-1` from `module_run()`), `fs` entered its IPC loop backed by zero kernel memory blocks.

### How We Fixed It
1. **Computed `FS_RAMDISK_KBLOCKS` dynamically (`fs_server.cpp`):** Included `config.h` and applied integer ceiling division:
   ```cpp
   static const int FS_RAMDISK_KBLOCKS =
       (FS_NUM_BLOCKS * FS_BLOCK_SIZE + MEM_BLOCK_SIZE - 1) / MEM_BLOCK_SIZE;
   ```
2. **Failed cleanly on OOM in `fs_step()`:** When `kern_mem_alloc(self, FS_RAMDISK_KBLOCKS) != 0`, log `fs init failed: need <N> free memory block(s)` to both `kern_trace` and `kern_metrics`, set `self.burst_left = 0`, and return immediately. In `kernel.cpp::schedule_cpu()`, `if (p->burst_left == 0)` immediately transitions the process `RUNNING -> EXIT`, freeing any slot cleanly so `run fs` can be retried once memory is freed.
3. **Parameterized the startup trace:** Formatted with `FS_NUM_BLOCKS` and `FS_BLOCK_SIZE` (`fs started: RAM-disk %d blocks x %d B ready`).

### How It Is Verified (Tests)
- `tests/test_fs_ipc.cpp` (Section 8): Kills `fs` (confirming 32 blocks freed), spawns `fill1 50 32` leaving `< 32` free blocks, runs `run fs`, verifies `!module_running(fs)` and `mem_blocks == 0`, then kills `fill1`, runs `run fs` again, and verifies `fs` starts with `32` blocks and a freshly formatted RAM-disk.

---

## 6. Console UX & Specification Mismatches Resolved

- **Severity:** `[LOW]`
- **Affected Files & Functions:**
  - `shell.cpp`: `print_prompt()`, `cmd_help()`, `cmd_ps_one()`, `cmd_top()`, `bar()`, `execute()`, `shell_init()`, `shell_poll()`
  - `kernel.cpp`: `gantt_print()`
  - `fs_server.cpp`: `do_list()`, `do_map()`
  - `fs_shell.cpp`: `fs_shell_try_execute()`, `fs_shell_on_reply()`, `print_fs_reply()`
  - `demo_module.cpp`: `demo_step()`

### 6a. Gantt Chart Default Window, Tick Ruler, and Idle Legend
- **Observed Symptom:** Typing `gantt` printed 60 ticks instead of the 20 ticks specified in `Solus_OS_Quick_Reference.pdf`, showed unlabeled `|` marks every 10th tick, and printed a bare `Legend:` with nothing after it when all CPUs were idle.
- **Root Cause:** `shell.cpp::execute()` initialized `int n = GANTT_LEN;` (`60`), and `kernel.cpp::gantt_print()` printed only the `|` bar without tick numbers and unconditionally printed `"Legend:\n"` when `nseen == 0`.
- **How We Fixed It:** Clamped default `gantt` width to `int n = (GANTT_LEN < 20) ? GANTT_LEN : 20;` in `shell.cpp`; added a decimal tick-number ruler aligned to the 6-char `"CPU%d  "` prefix (`next_free = col + len + 1` preventing digit overlap) and explicit `Legend: (all idle)` when `nseen == 0` in `kernel.cpp::gantt_print()`.
- **Verification:** `tests/test_fs_ipc.cpp` asserts `Gantt chart, ticks 6..25`, numeric ruler ticks `10`/`20` with `|`, `Legend: (all idle)` when idle, `(PID ...)` when busy, and zero ANSI escapes.

### 6b. Process/System Snapshot Formatting, `help` Layout, and `fsmap` Byte Totals
- **Observed Symptom:** `ps 1` printed `CPU          : -1` for blocked/ready processes (inconsistent with `-` in `ps`), `top` printed `1 CPUs` when `NUM_CPUS == 1` and omitted byte totals for kernel memory, `help` printed a blank `module fs commands:` line and omitted `scripts`, and `fsmap` showed only block counts without bytes.
- **Root Cause:** `cmd_ps_one()` printed raw `p->cpu` (`-1`), `cmd_top()` hardcoded `"%d CPUs"` and lacked `mem_used() * MEM_BLOCK_SIZE` byte formatting, `cmd_help()` printed every registered module even when `m->commands == nullptr`, and `do_map()` formatted only `used %d/%d blocks`.
- **How We Fixed It:**
  - `shell.cpp::cmd_ps_one()`: Prints `-` when `p->cpu < 0`.
  - `shell.cpp::cmd_top()`: Uses `NUM_CPUS == 1 ? "" : "s"`, adds `(%d/%d B)` byte totals, guards `mem_total() ? ... : 0`, and clamps `bar()` to `0..10`.
  - `shell.cpp::cmd_help()`: Skips modules with `!m->commands || !m->commands[0]`, aligns categories (`General`, `Processes`, `Memory`, `Debug`, `Modules`, `File Sys`), adds `scripts`, `kill <pid> (e.g. kill 2)`, and `ls [-l]`.
  - `fs_server.cpp::do_map()`: Prints plain-text `used %d/%d blocks (%d/%d B)` (max 33 chars, zero ANSI escapes inside `Message::payload`).
- **Verification:** `tests/test_fs_ipc.cpp` verifies `CPU          : -` (never `-1`), `help` layout (including `scripts`, `ls [-l]`, `demo` commands, and no `module fs` line), `top` CPU/byte formatting, and `fsmap` `(128/8192 B)`.

### 6c. Linux-Style `ls` / `ls -l` and Verbatim `echo`
- **Observed Symptom:**
  1. `ls` always printed a 3-column table (`NAME  SIZE  FIRST_BLK`) plus a footer line (`(no files) 0/128 blocks used` or `X file(s), Y/128 blocks used`), rather than compact Linux-style filenames with an optional `-l` long view and no summary footer.
  2. `echo Hello Solus 123!` in the `demo` module output `ECHO: HELLO SOLUS 123!` (injecting an `ECHO: ` prefix and uppercasing every character).
- **Root Cause:**
  1. `fs_server.cpp::do_list()` unconditionally emitted the table header, one row per file, and a trailing `blocks used` footer regardless of arguments, and `fs_shell.cpp` rejected any `ls` flags (`a.size() != 1`).
  2. `demo_module.cpp::demo_step()` prefixed `"ECHO: "` and looped through input with `toupper((unsigned char)*c)`.
- **How We Fixed It:**
  1. **`fs_server.cpp::do_list()` (`FS_LS_LINE_MAX = 60`):** Collects active directory entries (`e && e->in_use`). For 0 files (both `arg1 == 0` and `arg1 == 1`), sends a single empty-payload `FS_REPLY` (`status = 0, arg1 = 0, arg2 = 0, payload = ""`). For `req.arg1 == 0` (`ls`), packs filenames separated by `"  "` into plain-text lines up to 60 characters (`arg2 = 1` on intermediate lines, `arg2 = 0` on the final line, no header/footer). For `req.arg1 == 1` (`ls -l`), sends header `"NAME             SIZE   FIRST_BLK"` (`arg2 = 1`) and file rows (`arg2 = 0` on the last row, no footer).
  2. **`fs_shell.cpp`:** Maps `ls` -> `FS_LIST (arg1 = 0)`, `ls -l` -> `FS_LIST (arg1 = 1)`, and other arguments -> red `usage: ls [-l]`. In `fs_shell_on_reply()`, suppresses printing when `m.status >= 0 && m.payload[0] == '\0'` (still clearing `still_waiting` on `m.arg2 == 0` and returning `false`), so empty `ls` returns directly to `solus> ` without a blank line.
  3. **`demo_module.cpp::demo_step()`:** Removed `#include <cctype>`, removed `"ECHO: "` and `toupper()`, skipped leading `' '` and `'\t'`, and copied the remaining text verbatim via `snprintf(reply, sizeof(reply), "%s", text);`.
- **Verification:** `tests/test_fs_ipc.cpp` (Sections 1b, 5b, 9) verifies empty `ls`/`ls -l` returning cleanly to prompt with no `(no files)`/`blocks used`/`NAME`, `ls extra` printing red `usage: ls [-l]`, `ls` with 1 file, 2 files (`alpha  beta`), and 7 files wrapping cleanly across `<= 60`-char lines, `ls -l` with no footer, and `echo Hello Solus 123!` / bare `echo` / `count` exact verbatim output.

### 6d. Prompt and Response Visual Clarity
- **Observed Symptom:** The prompt stayed `solus> ` even while the kernel scheduler was paused (`g_paused == true`), the boot banner did not remind users to start the file system (`run fs`), and command success/error feedback blended visually into plain table output.
- **Root Cause:** `shell.cpp` hardcoded `printf("solus> ")` in both `prompt()` and `shell_poll()` without checking `g_paused`, and neither `shell.cpp` nor `fs_shell.cpp` distinguished status responses visually.
- **How We Fixed It:** Unified prompt rendering in `shell.cpp::print_prompt()` (`solus [PAUSED]> ` when `g_paused`, `solus> ` otherwise), updated `shell_init()` to print `Type 'help' for commands, 'run fs' to start the file system.`, and added local `CLR_OK` (`\x1b[32m` green), `CLR_ERR` (`\x1b[31m` red), and `CLR_RST` (`\x1b[0m`) constants in `shell.cpp` and `fs_shell.cpp` exclusively for command success and error/usage responses. All prompts, tables, `cat` data, `ls`/`ls -l`, `fsmap`, `fsstat`, `MOD_REPLY`, and every IPC `Message::payload` remain 100% pure plain text (zero ANSI escapes in `kernel.cpp`, `mem.cpp`, `fs_server.cpp`, and no `ui.h`/`ui.cpp`).
- **Verification:** `tests/test_fs_ipc.cpp` asserts plain monochrome `solus> ` and `solus [PAUSED]> ` prompts, green `\x1b[32m` on success responses, red `\x1b[31m` on error/usage responses, zero ANSI escapes on tables/raw `cat`/`ls`/`echo`, and zero forbidden ANSI codes (yellow/blue/magenta/cyan/gray/bold) across all captured stdout.

---

## Defense Quick-Study Notes

1. **Why must `fs_open(..., FS_MODE_WRITE)` check `fs_is_open(idx)` before calling `fs_truncate(idx)`?**
   Because another open descriptor may hold a valid byte `offset` into the file's FAT block chain; freeing those blocks out from under an open fd would leave it pointing at freed or reallocated blocks. Checking `fs_is_open(idx)` first returns `ERR_BUSY` without altering disk state, and truncating only after finding a free `g_open[]` slot also prevents truncation when the open-file table (`FS_MAX_OPEN = 16`) is full.
2. **Why did `cat` lose only the first 63 bytes on a 100-byte file, not on a 50-byte file?**
   Because `CHUNK_MAX = sizeof(Message::payload) - 1 = 63`. Files `<= 63` bytes complete in a single `FS_READ` reply. Files `> 63` bytes trigger a second `FS_READ`; the old code re-emitted `\r\x1b[K` on chunk 2, wiping the line where chunk 1 had been printed without a newline.
3. **How can `shell_poll()` safely detect a dropped reply without false positives?**
   It runs after draining all messages currently in PID 1's mailbox. If `g_waiting` is still true while the target module `mp` is `P_BLOCKED` with `mp->mailbox_len == 0` AND PID 1 has `sh->mailbox_len == 0`, the server has already finished processing and returned to `ipc_receive(..., true)`, so no further reply will ever be sent.
4. **How does `fs_server` exit cleanly on OOM without crashing or leaking?**
   Setting `self.burst_left = 0` inside `fs_step()` and returning immediately lets `kernel.cpp::schedule_cpu()` hit `if (p->burst_left == 0)`, transition the PCB to `P_EXIT`, release the CPU, and call `mem_free_all(p->pid)` cleanly at the end of the same tick.
5. **Why are ANSI color escape codes kept out of `fs_server.cpp` and IPC `Message::payload`?**
   `Message::payload` is fixed at 64 bytes (`63` usable chars) and acts as a clean IPC data channel between user-space services and any client. Keeping formatting/coloring exclusively at the shell presentation layer (`shell.cpp`, `fs_shell.cpp`) preserves payload capacity, decouples the file server from terminal control sequences, and keeps `cat` raw output and automated IPC checks clean.
