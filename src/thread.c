/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "thread.h"
#include "lapic.h"
#include "cpu.h"
#include "gdt.h"
#include "reg.h"
#include <process.h>
#include <kheap.h>
#include <spl.h>
#include <mem.h>
#include <sched.h>
#include <syscall.h>
#include <ksym.h>
#include <spc.h>

#include "intr.h"
#include <log.h>
#include "uapi.h"
#include "syscall.h"
#include "ipc.h"

#ifdef TACHYON_TEST_BOOT
#include "io.h"
#include "boottest.h"
#endif

static bool thr_syscall_handler(interrupt_t* state) {
    switch(sysc_get_call(state)) {
    case SysThrExit:
        sysc_call(state, (syscall_handler_t)thr_exit_current);
        return true;
    default:
        return false;
    }
}

void thr_init() {
    intr_add(SYSC_INTERRUPT, thr_syscall_handler);
}

thread_t* thr_create(process_t* parent, thread_start_t entry, thread_isolation_t isolation) {
    INTR_KERNEL_GUARD;
    thread_t* thr = kheap_alloc(sizeof(thread_t));

    if(!thr)
        return NULL;
    memset(thr, 0, sizeof(thread_t));

    thr->id = prc_next_tid(parent);
    thr->parent = parent;
    thr->isolation = isolation;
    thr->context = kheap_alloc(sizeof(thr_context_t));
    if(!thr->context) {
        kheap_free(thr);
        return NULL;
    }
    thr->priority = parent->priority;

    memset(thr->context, 0, sizeof(thr_context_t));
    thr_ctx_init_extended(thr->context);

    // TODO: error checking

    if(isolation == IsolationKernel) {
        thr->context->state.ss = GDT_KDATA64;
        thr->context->state.cs = GDT_KCODE64;
        thr->stka = kstack_allocator;
    } else {
        thr->context->state.ss = GDT_UDATA64 | RING_USERSPACE;
        thr->context->state.cs = GDT_UCODE64 | RING_USERSPACE;
        thr->stka = parent->stka;
    }

    thr->stack = stka_alloc(thr->stka);
    if(!thr->stack) {
        kheap_free(thr->context);
        kheap_free(thr);
        return NULL;
    }
    thr->state = Runnable;

    thr->context->state.rip = (uintptr_t)uapi_thr_trampoline;
    thr->context->state.rdi = (uintptr_t)entry;
    thr->context->state.rflags = FL_IF; // enable interrupts when starting thread.
    thr->context->state.rsp = thr->stack->top - (sizeof(uintptr_t) * 2);
    thr->context->thread = thr;
    prc_add_thread(parent, thr);

    return thr;
}

thread_t* thr_delete(thread_t* thr) {
    INTR_KERNEL_GUARD;
    if(!thr)
        return NULL;
    if(thr->running || thr->ready_queued || thr->wait_queued || thr->reap_queued)
        fatal("cannot delete a running or queued thread\n");
    ipc_thread_cancel(thr);
    sched_cancel_wait(thr);
    prc_remove_thread(thr->parent, thr);
    if(thr->context) {
        kheap_free(thr->context);
    }
    if(thr->stack) {
        stka_free(thr->stka, thr->stack);
    }
    kheap_free(thr);

    return NULL;
}

thread_t* thr_switch(thread_t* target) {
    thr_context_t* old = thr_ctx_get();
    thr_ctx_set(target->context);

    if(old->thread == NULL) {
        // this is a dummy context, as the cpu context may never
        // be NULL. This is only created when initializing a CPU.

        // to avoid having to check whether there was a running
        // thread, return the new thread as old one. This saves
        // the caller from having to check NULLs.
        if(spc_current() != target->parent->space)
            spc_switch(target->parent->space);
        return target;
    }

    if(old->thread->parent != target->parent) {
        spc_switch(target->parent->space);
    }

    return old->thread;
}

thread_t* thr_current() {
    thr_context_t* ctx = thr_ctx_get();

    return ctx->thread;
}

void thr_abort(thread_t* target) {
    bool acquired = false;
    bool remote = target != thr_current();
    if(remote)
        acquired = intr_kernel_begin();
    else if(intr_state() || (cpu_locals(cpu_current_id())->tlb_ready &&
                            !cpu_locals(cpu_current_id())->kernel_locked))
        fatal("self-abort requires a saved interrupt frame\n");
    ipc_thread_cancel(target);
    sched_cancel_wait(target);
    target->state = Aborting;

    error("thread %d in process %d aborted!\n", target->id, target->parent->id);

#ifdef TACHYON_TEST_BOOT
    if(target->parent->id == 0 || !boottest_user_abort_expected) {
        outl(0x11, 0xf4);
    }
#endif

    list_t* trace = ksym_trace();
    ksym_write_trace(Error, trace);
    ksym_delete(trace);

    if(target->parent->id == 0) {
        // uh oh - kernel thread crashed....!!
        abort();
    }

    if(target == thr_current())
        sched_schedule();
    else if(!target->running)
        sched_terminate(target);
    else if(!lapic_send_ipi(target->running_cpu, IRQ_RESCHEDULE))
        fatal("cannot abort remote thread\n");
    if(remote)
        intr_kernel_end(&acquired);
}

void thr_exit(thread_t* thread) {
    bool acquired = false;
    bool remote = thread != thr_current();
    if(remote)
        acquired = intr_kernel_begin();
    else if(intr_state() || (cpu_locals(cpu_current_id())->tlb_ready &&
                            !cpu_locals(cpu_current_id())->kernel_locked))
        fatal("self-exit requires a saved interrupt frame\n");
    ipc_thread_cancel(thread);
    sched_cancel_wait(thread);
    trace("thread %d in process %d exiting normally\n", thread->id, thread->parent->id);
    if(thread->state != Aborting)
        thread->state = Exited;

    if(thread == thr_current())
        sched_schedule();
    else if(!thread->running)
        sched_terminate(thread);
    else if(!lapic_send_ipi(thread->running_cpu, IRQ_RESCHEDULE))
        fatal("cannot stop remote thread\n");
    if(remote)
        intr_kernel_end(&acquired);
}

void thr_exit_current() {
    thr_exit(thr_current());
}
