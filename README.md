# Solus OS - v0.2

## Build
Windows (MSYS2 / MinGW g++):
  g++ -std=c++17 -O2 -o solus.exe main.cpp kernel.cpp shell.cpp platform.cpp mem.cpp ipc.cpp module.cpp demo_module.cpp
Visual Studio: Console project, add all .cpp/.h files, C++17.     Linux/macOS (testing): make

## Files
config.h        named constants (TICK_RATE_HZ, NUM_CPUS, TIME_QUANTUM, MEM_BLOCKS, MBOX_SIZE ...)
message.h       the IPC message struct + message types (freeze as a team)
platform.*      Windows vs Linux keyboard/sleep/time
kernel.*        timer, PCB table, Round Robin scheduler, trace log, proc_block / proc_wake
mem.*           fixed-block memory manager, `mem`
ipc.*           mailboxes, ipc_send / ipc_receive, kernel calls (kern_trace, kern_metrics, kern_mem_alloc)
module.*        module hook: register, `run <module>`, command routing
demo_module.*   example module (echo / count) showing the pattern fs_server must follow
shell.*         line editor, commands, shell_poll() collects module replies
main.cpp        simulation loop

## Commands
help clear time exit | ps, ps <pid>, top | spawn <name> [burst] [blocks], kill <pid>
mem | trace [n], trace on|off | pause, step [n], resume | run [module] | module commands (echo, count)

## How a module plugs in (for the module sub-team)
1. Write a task function:  void fs_step(PCB& self)
   - first tick: kern_mem_alloc / kern_metrics / kern_trace
   - then:  Message m; if (ipc_receive(self.pid, &m, true) != 1) return;   // blocks when empty
   - handle m (type MOD_CMD, full command line in m.payload), answer with ipc_reply_text(...)
2. Write register_fs_module() (see demo_module.cpp) and add it in modules_init() in module.cpp.
3. Add the new .cpp files to the build command / Makefile.

## Still TODO
- fs_server module (RAM-disk file system) and its shell commands
- Optional: scripted processes (list of steps) instead of plain burst workloads
