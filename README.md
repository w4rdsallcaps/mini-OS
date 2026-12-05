# Solus OS - kernel skeleton (v0.1)

## Build
Windows (MSYS2 / MinGW g++):  g++ -std=c++17 -O2 -o solus.exe main.cpp kernel.cpp shell.cpp platform.cpp
Visual Studio: create a Console project, add all .cpp/.h files, set C++17.
Linux/macOS (testing only):   make

## Files
config.h    named constants (TICK_RATE_HZ, NUM_CPUS, TIME_QUANTUM, ...)
message.h   the IPC message struct (agree and freeze it as a team; not used yet)
platform.*  Windows vs Linux keyboard/sleep/time (only file with #ifdef _WIN32)
kernel.*    timer ticks, PCB table, Round Robin scheduler (per virtual CPU), trace log
shell.*     line editor + commands
main.cpp    simulation loop (polls keyboard every pass, ticks every 1000/TICK_RATE_HZ ms)

## Works now
help clear time exit | ps, ps <pid>, top | spawn <name> [burst], kill <pid>
trace [n], trace on|off | pause, step [n], resume

## Try this
spawn a 8, spawn b 5, ps, pause, step 3, trace 8, ps 2, resume, top
Then change NUM_CPUS or TIME_QUANTUM in config.h, rebuild, and predict what changes.

## TODO (next pieces)
1. mem + fixed-block memory manager        (fills "Memory" in top and "memory held" in ps <pid>)
2. IPC mailboxes: send/receive, BLOCKED + waiting_for, mailbox_len   (uses message.h)
3. Module hook: run <module> creates a task that talks to the kernel over IPC
4. Move the shell from "polled by main()" to a real task that sends/receives messages
5. fs_server module (RAM-disk file system) and its top line
