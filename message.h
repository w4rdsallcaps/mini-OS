// message.h - the ONE IPC message format used by every task (shell, modules, kernel).
// Frozen: change only with the team lead's approval. New types are only ever APPENDED at the
// end of the enum, so existing values never change.
// The FS_* types come from the proposal; the implemented module hook uses MOD_CMD / MOD_REPLY.
#pragma once
#include <cstdint>  

enum MsgType : uint8_t {
    MSG_NONE = 0,
    // shell <-> fs_server (file management module)
    FS_CREATE, FS_DELETE, FS_RENAME, FS_OPEN, FS_CLOSE, FS_READ, FS_WRITE,
    FS_LIST, FS_MAP, FS_STAT, FS_REPLY,
    // module -> kernel (kernel calls: dst_pid = 0)
    KERN_MEM_ALLOC, KERN_TRACE, KERN_METRICS,
    // shell <-> any module (generic command / reply)
    MOD_CMD, MOD_REPLY,
    // shell -> any process: plain text typed with `send <pid> <text>` (wakes a WAITing script)
    USER_MSG
};

struct Message {
    uint32_t msg_id;       // unique per request; the reply echoes it
    uint16_t src_pid;      // sender
    uint16_t dst_pid;      // receiver (0 = kernel)
    uint8_t  type;         // MsgType
    int32_t  arg1;         // fd / index / mode / bytes
    int32_t  arg2;         // length / offset
    char     name[16];     // file name
    char     payload[64];  // data (one FS block) or short text
    int16_t  status;       // 0 = OK, negative = error code
    uint32_t tick;         // tick when sent (for the trace)
};
