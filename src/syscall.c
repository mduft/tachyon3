/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include <syscall.h>
#include <extp.h>
#include <thread.h>
#include <log.h>
#include <sched.h>
#include <process.h>
#include <systime.h>

static uintptr_t sysc_info(syscall_t call, uintptr_t param0, uintptr_t param1) {
    switch(call) {
    case SysProcessId:
        return thr_current()->parent->id;
    case SysUptime:
        return systime();
    default:
        fatal("invalid information syscall\n");
    }
}

static bool sysc_info_handler(interrupt_t* state) {
    switch(sysc_get_call(state)) {
    case SysProcessId:
    case SysUptime:
        sysc_call(state, sysc_info);
        return true;
    default:
        return false;
    }
}

uintptr_t sysc_call(interrupt_t* state, syscall_handler_t handler) {
    thread_t* thr = state->ctx->thread;

    if(!thr)
        fatal("no thread associated with execution context!\n");

    thr->syscall++;

    state->ctx->state.rax = handler(sysc_get_call(state),
        state->ctx->state.rsi, state->ctx->state.rdx);

    thr->syscall--;
    return state->ctx->state.rax;
}

void sysc_init() {
    intr_set_mode(SYSC_INTERRUPT, GateModeMultiHandler);
}

void sysc_register_info(void) {
    intr_add(SYSC_INTERRUPT, sysc_info_handler);
}

bool sysc_active() {
    thread_t* thr = thr_ctx_get()->thread;

    if(!thr)
        fatal("no thread associated with execution context!\n");

    return (thr->syscall > 0);
}

syscall_t sysc_get_call(interrupt_t* state) {
    return state->ctx->state.rdi;
}
