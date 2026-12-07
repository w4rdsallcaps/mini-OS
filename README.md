# Solus OS - v0.2

## Build
Windows (MSYS2 UCRT64 / MinGW g++), from this folder:
  g++ -std=c++17 -Wall -Wextra -O2 -o solus.exe *.cpp
  ./solus.exe
Linux/macOS (testing): make
Test programs go in tests/ (each has its own main(), so they must not sit next to the main sources).

## Files
config.h        named constants (TICK_RATE_HZ, NUM_CPUS, TIME_QUANTUM, MEM_BLOCKS, MBOX_SIZE, GANTT_LEN ...)
message.h       the IPC message struct + message types (frozen; new types are only appended)
platform.*      Windows vs Linux keyboard/sleep/time
kernel.*        timer, PCB table, Round Robin scheduler, trace log, proc_block / proc_wake, Gantt history
workload.*      scripted workloads (WORK n / WAIT / LOOP), started with `spawn <script>`
mem.*           fixed-block memory manager, `mem`
ipc.*           mailboxes, ipc_send / ipc_receive, kernel calls (kern_trace, kern_metrics, kern_mem_alloc)
module.*        module hook: register, `run <module>`, command routing
demo_module.*   example module (echo / count) showing the pattern fs_server must follow
shell.*         line editor, commands, the shell task (PID 1), shell_poll() collects module replies
main.cpp        simulation loop

## Commands
General   : help, clear, time, exit
Processes : ps, ps <pid>, top, kill <pid>, gantt [n]
            spawn <name> [burst] [blocks]   plain workload (default burst 10, 1 block)
            spawn <script>                  scripted workload; `scripts` lists them (cpu, long, waiter, server)
            send <pid> <text>               USER_MSG from the shell; wakes a process BLOCKED in WAIT
Memory    : mem
Debug     : trace [n], trace on|off, pause, step [n], resume
Modules   : run [module], then the module's own commands (demo: echo, count)

## The shell task (PID 1)
The keyboard is read in main() (the console driver), so typing works even while paused.
The shell task sleeps BLOCKED ("keyboard input") between commands; pressing Enter wakes it,
it runs one tick and blocks again. While a module command is in progress it is BLOCKED on
"reply:<module>" instead. So `ps` / `top` usually show the shell READY: your own Enter just woke it.

## How a module plugs in (for the module sub-team)
1. Write a task function:  void fs_step(PCB& self)
   - first tick: kern_mem_alloc / kern_metrics / kern_trace
   - then:  Message m; if (ipc_receive(self.pid, &m, true) != 1) return;   // blocks when empty
   - handle m (type MOD_CMD, full command line in m.payload), answer with ipc_reply_text(...)
   - module commands are at most 63 characters (the shell refuses longer ones)
2. Write register_fs_module() (see demo_module.cpp) and add it in modules_init() in module.cpp.
3. New .cpp files are picked up automatically by the *.cpp build line and the Makefile.

## Still TODO
- fs_server module (RAM-disk file system) and its shell commands (module sub-team)
- register_fs_module() in modules_init() once fs_server exists
