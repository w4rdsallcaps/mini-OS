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

// Reserved for the memory manager (not implemented in this skeleton yet)
constexpr int MEM_BLOCKS     = 64;
constexpr int MEM_BLOCK_SIZE = 256;
