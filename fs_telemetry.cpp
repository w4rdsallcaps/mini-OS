#include "fs_telemetry.h"
#include "ipc.h"
#include <cstdio>

void fs_telemetry_update_top(PCB& self, int files, int used_blocks, int total_blocks,
                             int open_fds, int ops, const char* last_op) {
    char met[METRICS_TEXT];
    snprintf(met, sizeof(met), "files %d blocks %d/%d open fds %d ops %d last %s",
             files, used_blocks, total_blocks, open_fds, ops, last_op ? last_op : "-");
    kern_metrics(self, met);
}

void fs_telemetry_trace_create(PCB& self, const char* name, int first_blk) {
    char buf[TRACE_TEXT];
    snprintf(buf, sizeof(buf), "FS_CREATE %s blk=%d", name, first_blk);
    kern_trace(self, buf);
}

void fs_telemetry_trace_delete(PCB& self, const char* name, int freed_blocks) {
    char buf[TRACE_TEXT];
    snprintf(buf, sizeof(buf), "FS_DELETE %s freed=%d", name, freed_blocks);
    kern_trace(self, buf);
}

void fs_telemetry_trace_rename(PCB& self, const char* old_name, const char* new_name) {
    char buf[TRACE_TEXT];
    snprintf(buf, sizeof(buf), "FS_RENAME %s -> %s", old_name, new_name);
    kern_trace(self, buf);
}

void fs_telemetry_trace_open(PCB& self, const char* name, int fd) {
    char buf[TRACE_TEXT];
    snprintf(buf, sizeof(buf), "FS_OPEN %s fd=%d", name, fd);
    kern_trace(self, buf);
}

void fs_telemetry_trace_close(PCB& self, int fd) {
    char buf[TRACE_TEXT];
    snprintf(buf, sizeof(buf), "FS_CLOSE fd=%d", fd);
    kern_trace(self, buf);
}

void fs_telemetry_trace_rw(PCB& self, bool is_write, int fd, int bytes) {
    char buf[TRACE_TEXT];
    snprintf(buf, sizeof(buf), "%s fd=%d len=%d", is_write ? "FS_WRITE" : "FS_READ", fd, bytes);
    kern_trace(self, buf);
}