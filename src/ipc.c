/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */

#include "ipc_internal.h"
#include "syscall.h"
#include "process.h"
#include "thread.h"
#include "vmem.h"
#include "spc.h"
#include "log.h"
#include "sched.h"
#include "intr.h"

bool ipc_user_range(uintptr_t address, size_t length, bool writable) {
    if(!length)
        return true;
    if(address > (uintptr_t)-1 - (length - 1))
        return false;
    uintptr_t last = address + length - 1;
    spc_t space = spc_current();
    for(;;) {
        if(writable ? !vmem_user_writable(space, address) : !vmem_user_readable(space, address))
            return false;
        if((address >> 12) == (last >> 12))
            return true;
        address = (address & ~(uintptr_t)0xfff) + 0x1000;
    }
}

ipc_status_t ipc_bad_pointer(void) {
    error("invalid IPC message pointer\n");
    thr_abort(thr_current());
    return IpcInvalidMessage;
}

bool ipc_resume(thread_t* thread) {
    if(!thread->ipc_operation)
        return true;
    ipc_status_t status;
    bool ready = thread->ipc_operation == SysIpcCall ?
        ipc_service_resume(thread, &status) : ipc_channel_resume(thread, &status);
    if(ready) {
        thread->ipc_operation = 0;
        thread->context->state.rax = status;
    }
    return ready;
}

void ipc_thread_cancel(thread_t* thread) {
    INTR_KERNEL_GUARD;
    thread->ipc_operation = 0;
}

void ipc_process_destroy(process_t* process) {
    INTR_KERNEL_GUARD;
    intr_disable();
    ipc_channel_process_destroy(process);
    ipc_service_process_destroy(process);
    intr_enable(true);
}

static bool ipc_syscall_handler(interrupt_t* state) {
    syscall_t call = sysc_get_call(state);
    if(call == SysIpcCall) {
        sysc_call(state, ipc_service_call);
        if(state->ctx->thread->ipc_operation)
            sched_schedule();
        return true;
    }
    if(call < SysIpcCreate || call > SysIpcClose)
        return false;
    thread_t* thread = state->ctx->thread;
    uintptr_t first = state->ctx->state.rsi;
    uintptr_t second = state->ctx->state.rdx;
    ++thread->syscall;
    ipc_status_t status;
    switch(call) {
    case SysIpcCreate: status = ipc_channel_open(true, first); break;
    case SysIpcOpen:   status = ipc_channel_open(false, first); break;
    case SysIpcSend:   status = ipc_channel_io(thread, true, first, second); break;
    case SysIpcRecv:   status = ipc_channel_io(thread, false, first, second); break;
    case SysIpcClose:  status = ipc_channel_close(thread->parent, first); break;
    default:          status = IpcUnsupported; break;
    }
    state->ctx->state.rax = status;
    --thread->syscall;
    if(thread->ipc_operation)
        sched_schedule();
    return true;
}

void ipc_init(void) {
    ipc_service_init();
    intr_add(SYSC_INTERRUPT, ipc_syscall_handler);
}
