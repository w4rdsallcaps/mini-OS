// config.h - Solus OS named constants (shared by kernel, shell, and modules)
// Change a value here and rebuild: the defense may ask you to do exactly that.
#pragma once

constexpr int TICK_RATE_HZ  = 10;   // simulated timer ticks per real second
constexpr int NUM_CPUS      = 2;    // virtual CPUs (all updated in turn, every tick)
constexpr int MAX_PROCS     = 16;   // size of the process table
constexpr int TIME_QUANTUM  = 3;    // Round Robin time slice, in ticks
constexpr int MAX_NAME      = 16;   // max process / file name length (incl. '\0')
constexpr int TRACE_SIZE    = 128;  // entries in the circular trace buffer
constexpr int TRACE_TEXT    = 72;   // max characters per trace entry

// Kernel memory manager: fixed-size blocks
constexpr int MEM_BLOCKS     = 64;
constexpr int MEM_BLOCK_SIZE = 256;

// IPC and modules
constexpr int MBOX_SIZE    = 40;   // messages a mailbox can hold (ls/fsmap send many reply lines)
constexpr int MAX_MODULES  = 8;    // modules that can be registered
constexpr int METRICS_TEXT = 64;   // length of a module's `top` line

// Debug displays
constexpr int GANTT_LEN    = 60;   // ticks of CPU history kept for the `gantt` command
