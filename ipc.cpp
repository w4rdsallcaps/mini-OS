#include "ipc.h"
#include "mem.h"
#include <cstdio>
#include <cstring>

struct Mailbox {
    Message q[MBOX_SIZE];     // circular queue of messages
    int head;                 // index of the oldest message
    int count;                // how many messages are waiting
};
static Mailbox  g_mbox[MAX_PROCS];       // one mailbox per process-table slot
static uint32_t g_next_msg_id = 1;

static int slot_of(PCB* p) { return (int)(p - proc_table()); }

void ipc_reset(PCB* p) {
    Mailbox& b = g_mbox[slot_of(p)];
    b.head = 0;
    b.count = 0;
    p->mailbox_len = 0;
}

const char* msg_type_name(int t) {
    switch (t) {
        case FS_CREATE: return "FS_CREATE";   case FS_DELETE: return "FS_DELETE";
        case FS_RENAME: return "FS_RENAME";   case FS_OPEN:   return "FS_OPEN";
        case FS_CLOSE:  return "FS_CLOSE";    case FS_READ:   return "FS_READ";
        case FS_WRITE:  return "FS_WRITE";    case FS_LIST:   return "FS_LIST";
        case FS_MAP:    return "FS_MAP";      case FS_STAT:   return "FS_STAT";
        case FS_REPLY:  return "FS_REPLY";
        case KERN_MEM_ALLOC: return "KERN_MEM_ALLOC";
        case KERN_TRACE:     return "KERN_TRACE";
        case KERN_METRICS:   return "KERN_METRICS";
        case MOD_CMD:   return "MOD_CMD";     case MOD_REPLY: return "MOD_REPLY";
        case USER_MSG:  return "USER_MSG";
    }
    return "MSG?";
}

// ------------------------------------------------------------ kernel calls (dst_pid == 0)
// The request is handed to the kernel as a message; the kernel fills in m.status.
static void kernel_service(Message& m, PCB* src) {
    m.payload[sizeof(m.payload) - 1] = '\0';
    m.status = 0;
    if (!src) { m.status = IPC_ERR_BADMSG; return; }
    switch (m.type) {
        case KERN_TRACE:
            trace_log("[%s] %s", src->name, m.payload);
            break;
        case KERN_METRICS:
            strncpy(src->metrics, m.payload, METRICS_TEXT - 1);
            src->metrics[METRICS_TEXT - 1] = '\0';
            break;
        case KERN_MEM_ALLOC:
            m.status = (int16_t)mem_alloc(src->pid, m.arg1);
            m.arg2 = src->mem_blocks;                 // blocks held after the request
            break;
        default:
            m.status = IPC_ERR_BADMSG;
    }
}

// ------------------------------------------------------------ send / receive
int ipc_send(int src_pid, int dst_pid, Message& m) {
    m.src_pid = (uint16_t)src_pid;
    m.dst_pid = (uint16_t)dst_pid;
    m.tick = g_ticks;
    if (m.msg_id == 0) m.msg_id = g_next_msg_id++;
    PCB* src = proc_find(src_pid);

    if (dst_pid == 0) {                               // kernel call
        kernel_service(m, src);
        return m.status;
    }
    PCB* dst = proc_find(dst_pid);
    if (!dst || dst->state == P_EXIT) return IPC_ERR_NODEST;
    Mailbox& b = g_mbox[slot_of(dst)];
    if (b.count == MBOX_SIZE) {
        trace_log("IPC PID %d -> PID %d %s DROPPED (mailbox full)", src_pid, dst_pid, msg_type_name(m.type));
        return IPC_ERR_FULL;
    }
    b.q[(b.head + b.count) % MBOX_SIZE] = m;          // enqueue at the tail
    b.count++;
    dst->mailbox_len = b.count;
    trace_log("IPC PID %d (%s) -> PID %d (%s) %s", src_pid, src ? src->name : "?",
              dst_pid, dst->name, msg_type_name(m.type));
    if (dst->state == P_BLOCKED) proc_wake(dst);      // a blocked receiver can run again
    return IPC_OK;
}

int ipc_receive(int pid, Message* out, bool block) {
    PCB* p = proc_find(pid);
    if (!p) return -1;
    Mailbox& b = g_mbox[slot_of(p)];
    if (b.count > 0) {
        *out = b.q[b.head];                           // dequeue from the head
        b.head = (b.head + 1) % MBOX_SIZE;
        b.count--;
        p->mailbox_len = b.count;
        return 1;
    }
    if (block) proc_block(p, "mailbox message");      // nothing to read: BLOCKED until a send
    return 0;
}

// ------------------------------------------------------------ helpers for modules
static int kern_call(PCB& self, int type, const char* text, int arg1) {
    Message m;
    memset(&m, 0, sizeof(m));
    m.type = (uint8_t)type;
    m.arg1 = arg1;
    if (text) strncpy(m.payload, text, sizeof(m.payload) - 1);
    return ipc_send(self.pid, 0, m);
}
int kern_trace(PCB& self, const char* text)   { return kern_call(self, KERN_TRACE, text, 0); }
int kern_metrics(PCB& self, const char* text) { return kern_call(self, KERN_METRICS, text, 0); }
int kern_mem_alloc(PCB& self, int n)          { return kern_call(self, KERN_MEM_ALLOC, nullptr, n); }

void ipc_reply_text(PCB& self, const Message& req, const char* text, bool more) {
    Message r;
    memset(&r, 0, sizeof(r));
    r.type = MOD_REPLY;
    r.msg_id = req.msg_id;                            // echo the request id
    r.arg1 = more ? 1 : 0;                            // 1 = more reply lines follow
    strncpy(r.payload, text, sizeof(r.payload) - 1);
    ipc_send(self.pid, req.src_pid, r);
}
