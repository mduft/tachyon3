/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "sched.h"
#include "log.h"
#include "spl.h"
#include "syscall.h"
#include "intr.h"
#include "tmr.h"
#include "process.h"
#include "systime.h"
#include "mem.h"
#include "uapi.h"
#include "ipc.h"
#include "lapic.h"

typedef struct {
    thread_t* head;
    thread_t* tail;
} ready_queue_t;

static ready_queue_t _sched_queues[PrioMaxPrio];
static spinlock_t _sched_lock;
static thread_t* _waiting;
static thread_t* _terminated;
static thread_t* _lifecycle;

static bool sched_syscall_handler(interrupt_t* state) {
    switch(sysc_get_call(state)) {
    case SysSchedule:
        sysc_call(state, (syscall_handler_t)sched_schedule);
        return true;
    case SysYield:
        sysc_call(state, (syscall_handler_t)sched_yield);
        return true;
    default:
        return false;
    }
}

void sched_init(void) {
    if(intr_state())
        fatal("interrupts may not be enabled in sched_init()\n");
    spl_init(&_sched_lock);
    memset(_sched_queues, 0, sizeof(_sched_queues));
    intr_add(SYSC_INTERRUPT, sched_syscall_handler);
}

void sched_start(void) {
    tmr_schedule(sched_schedule, SCHED_TIMESLICE_US, false);
    info("waiting for scheduler to take over ...\n");
    intr_enable(true);
    asm volatile("1: hlt; jmp 1b;");
}

static void ready_add(thread_t* thread) {
    if(thread->ready_queued)
        return;
    ready_queue_t* queue = &_sched_queues[thread->priority];
    thread->ready_next = NULL;
    thread->ready_prev = queue->tail;
    if(queue->tail)
        queue->tail->ready_next = thread;
    else
        queue->head = thread;
    queue->tail = thread;
    thread->ready_queued = true;
}

static void ready_remove(thread_t* thread) {
    if(!thread->ready_queued)
        return;
    ready_queue_t* queue = &_sched_queues[thread->priority];
    if(thread->ready_prev)
        thread->ready_prev->ready_next = thread->ready_next;
    else
        queue->head = thread->ready_next;
    if(thread->ready_next)
        thread->ready_next->ready_prev = thread->ready_prev;
    else
        queue->tail = thread->ready_prev;
    thread->ready_next = thread->ready_prev = NULL;
    thread->ready_queued = false;
}

static void wait_remove(thread_t* thread) {
    if(!thread->wait_queued)
        return;
    thread_t** link = &_waiting;
    while(*link && *link != thread)
        link = &(*link)->wait_next;
    if(!*link)
        fatal("scheduler wait linkage missing\n");
    *link = thread->wait_next;
    thread->wait_next = NULL;
    thread->wait_object = 0;
    thread->wait_queued = false;
}

static void wait_add(thread_t* thread, uintptr_t oid) {
    wait_remove(thread);
    ready_remove(thread);
    thread->state = Waiting;
    thread->wait_object = oid;
    thread->wait_next = _waiting;
    thread->wait_queued = true;
    _waiting = thread;
}

static bool sched_eligible(thread_t* thread, uint32_t cpu) {
    if(thread->idle)
        return thread->idle_cpu == cpu;
    if(thread->isolation == IsolationKernel)
        return lapic_is_bsp();
    return !thread->parent->scheduled || thread->parent->scheduled_cpu == cpu;
}

static thread_t* sched_choose(void) {
    uint32_t cpu = cpu_current_id();
    if(_terminated && _lifecycle && _lifecycle->ready_queued &&
       _lifecycle->state == Runnable && sched_eligible(_lifecycle, cpu))
        return _lifecycle;
    for(int i = PrioKernel; i >= PrioIdle; --i) {
        for(thread_t* thread = _sched_queues[i].head; thread; thread = thread->ready_next)
            if(sched_eligible(thread, cpu))
                return thread;
    }
    return NULL;
}

static void unblock(thread_t* thread) {
    wait_remove(thread);
    if(thread->state != Waiting)
        return;
    thread->state = Runnable;
    thread->preempt_at = 0;
    if(thread != thr_current())
        ready_add(thread);
}

static void retire(thread_t* thread) {
    wait_remove(thread);
    ready_remove(thread);
    thread->reap_next = _terminated;
    _terminated = thread;
    if(_lifecycle)
        unblock(_lifecycle);
}

void sched_schedule(void) {
    /* The interrupt frame, not this C stack, is the resumption point. */
    if(intr_state())
        fatal("scheduling requires interrupts disabled\n");
    spl_lock(&_sched_lock);
    thread_t* old = thr_current();
    thread_t* terminated_old = NULL;
    if(old && old->state == Runnable && old->preempt_at > systime() &&
       !(_terminated && old != _lifecycle)) {
        thread_t* next = sched_choose();
        if(!next || next->priority <= old->priority)
            goto done;
    }
    if(old) {
        if(old->parent != core)
            old->parent->scheduled = false;
        if(old->state == Yielded)
            old->state = Runnable;
        if(old->state == Runnable)
            ready_add(old);
        else if(old->state == Exited || old->state == Aborting) {
            wait_remove(old);
            ready_remove(old);
            terminated_old = old;
        }
    }

    for(;;) {
        thread_t* thread = sched_choose();
        if(!thread)
            fatal("no runnable thread, including idle\n");
        ready_remove(thread);
        /* Choose the successor before announcing cleanup, as before: the
         * lifecycle worker must not preempt the first startup kernel thread. */
        if(terminated_old) {
            retire(terminated_old);
            terminated_old = NULL;
        }
        /* Fresh contexts must also keep this interrupt handler non-preemptible.
         * The assembly return balances this nesting level before iret. */
        if(!thread->context->ifda_cnt)
            thread->context->ifda_cnt = 1;
        if(thread->parent != core) {
            thread->parent->scheduled = true;
            thread->parent->scheduled_cpu = cpu_current_id();
        }
        thr_switch(thread);
        /* ipc_resume may need the scheduler's wait/wake operations. */
        spl_unlock(&_sched_lock);
        bool ready = ipc_resume(thread);
        spl_lock(&_sched_lock);
        if(!ready) {
            if(thread->parent != core)
                thread->parent->scheduled = false;
            continue;
        }
        thread->preempt_at = systime() + SCHED_TIMESLICE_US;
        break;
    }
done:
    spl_unlock(&_sched_lock);
}

void sched_set_lifecycle(thread_t* thread) {
    intr_disable();
    spl_lock(&_sched_lock);
    _lifecycle = thread;
    spl_unlock(&_sched_lock);
    intr_enable(true);
}

void sched_lifecycle_wait(void) {
    intr_disable();
    spl_lock(&_sched_lock);
    if(thr_current() != _lifecycle)
        fatal("only the lifecycle thread may wait for cleanup\n");
    bool wait = !_terminated;
    if(wait)
        wait_add(_lifecycle, (uintptr_t)&_terminated);
    spl_unlock(&_sched_lock);
    /* Enter through a saved interrupt frame before switching stacks. */
    if(wait)
        uapi_sysc_call(SysSchedule, 0, 0);
    intr_enable(true);
}

thread_t* sched_take_terminated(void) {
    intr_disable();
    spl_lock(&_sched_lock);
    thread_t* thread = _terminated;
    if(thread)
        _terminated = thread->reap_next;
    spl_unlock(&_sched_lock);
    intr_enable(true);
    return thread;
}

void sched_yield(void) {
    thr_current()->state = Yielded;
    sched_schedule();
}

void sched_add(thread_t* thread) {
    intr_disable();
    spl_lock(&_sched_lock);
    if(thread->state == Runnable)
        ready_add(thread);
    else if(thread->state == Waiting)
        wait_add(thread, thread->wait_object);
    else
        fatal("cannot register a thread in this state\n");
    spl_unlock(&_sched_lock);
    intr_enable(true);
}

void sched_remove(thread_t* thread) {
    intr_disable();
    spl_lock(&_sched_lock);
    ready_remove(thread);
    wait_remove(thread);
    spl_unlock(&_sched_lock);
    intr_enable(true);
}

void sched_wait(thread_t* thread, uintptr_t oid) {
    if(intr_state())
        fatal("wait registration requires interrupts disabled\n");
    spl_lock(&_sched_lock);
    if(thread->state != Runnable && thread->state != Waiting)
        fatal("cannot wait a terminating thread\n");
    wait_add(thread, oid);
    spl_unlock(&_sched_lock);
}

void sched_wake(uintptr_t oid) {
    intr_disable();
    spl_lock(&_sched_lock);
    thread_t* thread = _waiting;
    while(thread) {
        thread_t* next = thread->wait_next;
        if(thread->wait_object == oid)
            unblock(thread);
        thread = next;
    }
    spl_unlock(&_sched_lock);
    intr_enable(true);
}

void sched_unblock(thread_t* thread) {
    intr_disable();
    spl_lock(&_sched_lock);
    unblock(thread);
    spl_unlock(&_sched_lock);
    intr_enable(true);
}

void sched_cancel_wait(thread_t* thread) {
    intr_disable();
    spl_lock(&_sched_lock);
    wait_remove(thread);
    spl_unlock(&_sched_lock);
    intr_enable(true);
}

void sched_terminate(thread_t* thread) {
    intr_disable();
    spl_lock(&_sched_lock);
    if(thread == thr_current() || (thread->state != Exited && thread->state != Aborting))
        fatal("cannot retire a running or live thread\n");
    retire(thread);
    spl_unlock(&_sched_lock);
    intr_enable(true);
}
