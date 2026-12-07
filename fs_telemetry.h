#pragma once
#include "kernel.h"

// Updates the module's live line in `top`:
// e.g. "files 2 blocks 3/128 open fds 1 ops 7 last WRITE"
void fs_telemetry_update_top(PCB& self, int files, int used_blocks, int total_blocks,
                             int open_fds, int ops, const char* last_op);

// Standardized trace events for the shared kernel trace log
void fs_telemetry_trace_create(PCB& self, const char* name, int first_blk);
void fs_telemetry_trace_delete(PCB& self, const char* name, int freed_blocks);
void fs_telemetry_trace_rename(PCB& self, const char* old_name, const char* new_name);
void fs_telemetry_trace_open(PCB& self, const char* name, int fd);
void fs_telemetry_trace_close(PCB& self, int fd);
void fs_telemetry_trace_rw(PCB& self, bool is_write, int fd, int bytes);