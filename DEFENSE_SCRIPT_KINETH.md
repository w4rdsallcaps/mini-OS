# Defense script - IPC, memory, module hook, integration (Kineth)

## Demo (load a known workload -> show state -> run -> show what changed -> explain why)
1. `help`, `mem`                  Empty pool: shell holds 1 block.
2. `run`, `run demo`              Module hook: lists modules, starts demo as its own task (PID 2).
3. `mem`                          Demo holds 2 blocks, then +2 after its kernel call (map chars show owners).
4. `pause`                        Scheduling stops; the shell still accepts commands.
5. `echo hello`                   Shell sends MOD_CMD through IPC and becomes BLOCKED.
6. `ps`                           Shell BLOCKED, WAITING_FOR = reply:demo. Demo READY, mailbox has 1 message.
7. `step 3`, then `ps`            Demo runs, replies; shell BLOCKED -> READY. Reply is printed.
8. `trace 14`                     Show: IPC send, BLOCKED -> READY, MEM alloc, KERN_TRACE, MOD_REPLY.
9. `resume`, `top`                Module line shows "messages handled"; Memory section shows used/free.
10. `spawn big 5 100`             Fails: not enough free blocks. `kill 2` then `mem`: its blocks are freed.

## Know these functions (where each answer lives)
- ipc_send (ipc.cpp): fills src/dst/tick/msg_id, copies into the destination's circular mailbox, wakes it
  if BLOCKED. dst == 0 = kernel call (handled in kernel_service). Full mailbox -> dropped, error returned.
- ipc_receive (ipc.cpp): pops the oldest message. If empty and block == true -> proc_block(...).
- proc_block / proc_wake (kernel.cpp): RUNNING/READY -> BLOCKED (frees the CPU, sets waiting_for);
  BLOCKED -> READY (back in the ready queue). schedule_cpu returns early if a step left RUNNING.
- mem_alloc / mem_free_all (mem.cpp): g_owner[b] = owner PID (0 = free). All-or-nothing request;
  blocks are freed when a process exits or is killed.
- module_run (module.cpp): proc_create with burst -1 (runs until killed), step = the module's function.
- shell_poll (shell.cpp): reads the shell's mailbox every loop pass, even when paused.

## Likely questions
- Why is the shell BLOCKED? It sent a MOD_CMD and waits for MOD_REPLY; waiting_for says from whom.
- What wakes it? ipc_send into its mailbox calls proc_wake.
- Why does the shell answer commands while paused? Keyboard and shell_poll run in main(), outside the
  scheduler. Only task step functions are frozen (be honest: the shell's input handling is the console driver).
- Why can the module not touch kernel data? It only calls ipc_send; kern_* helpers are messages with dst 0.
- Change MBOX_SIZE to 1 / MEM_BLOCKS to 8 / NUM_CPUS to 1: predict the effect, then show it.
- What happens if the module is killed while the shell waits? shell_poll detects EXIT, prints a message, wakes the shell.
