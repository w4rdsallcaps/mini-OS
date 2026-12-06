// ipc.h - interprocess communication by message passing (one mailbox per process).
//
//  send:    ipc_send(src, dst, msg)  copies msg into dst's mailbox; if dst was BLOCKED it is woken.
//           dst == 0 means "the kernel": a kernel call, handled immediately (see kern_* below).
//  receive: ipc_receive(pid, &msg, block)
//             returns 1 and fills msg if a message was waiting;
//             returns 0 if the mailbox is empty. With block == true the caller is also marked
//             BLOCKED (waiting_for = "mailbox message"), so the task step function must return.
#pragma once
#include "message.h"
#include "kernel.h"

enum { IPC_OK = 0, IPC_ERR_NODEST = -1, IPC_ERR_FULL = -2, IPC_ERR_BADMSG = -3 };

void ipc_reset(PCB* p);                                   // empty a mailbox (process creation)
int  ipc_send(int src_pid, int dst_pid, Message& m);
int  ipc_receive(int pid, Message* out, bool block);
const char* msg_type_name(int type);

// ---- helpers for module authors (each one is just a Message sent through ipc_send) ----
int  kern_trace(PCB& self, const char* text);             // append a line to the shared trace
int  kern_metrics(PCB& self, const char* text);           // set this module's line in `top`
int  kern_mem_alloc(PCB& self, int nblocks);              // ask for more memory blocks (0 = ok)
void ipc_reply_text(PCB& self, const Message& req, const char* text, bool more);
