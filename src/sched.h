/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "tachyon.h"
#include "thread.h"

/**
 * Scheduler default timeslice per thread in microseconds.
 */
#define SCHED_TIMESLICE_US (5*1000)

/**
 * Does some basic initialization for the scheduler.
 */
void sched_init();

/**
 * Does the real scheduling work. For all registered threads,
 * find one that is runnable, and make it current.
 *
 * Warning: May re-schedule the same thread if it's timeslice
 * is not used up, and the thread is still in a runable state!
 */
void sched_schedule();

/**
 * Yields the current thread, giving up it's remaining timeslice.
 * Calls sched_schedule() to make another thread current.
 */
void sched_yield();

/**
 * Starts the scheduler by setting up timers, etc. The calling
 * thread is halted. Make sure that the calling thread is either
 * in a non-runable state, or deals with this returning.
 */
void sched_start();

/**
 * Register a runnable or waiting thread with the scheduler.
 *
 * @param thread    the thread to register.
 */
void sched_add(thread_t* thread);

/**
 * Removes a thread from the scheduler. The thread won't be
 * scheduled anymore, regardless of it's state. This won't
 * destroy the thread, but only removes it from the queue.
 *
 * @param thread    the thread to remove.
 */
void sched_remove(thread_t* thread);

/** Take one terminated thread after the scheduler switched away from it. */
thread_t* sched_take_terminated(void);

/** Register the waiting lifecycle thread as the deferred cleanup worker. */
void sched_set_lifecycle(thread_t* thread);

/** Park the lifecycle thread until another terminated thread is queued. */
void sched_lifecycle_wait(void);

/**
 * Register a wait with interrupts disabled, in the same critical section
 * as the condition check. This does not switch contexts: a blocking syscall
 * must save its continuation and call sched_schedule before returning.
 * Kernel threads must enter a scheduling interrupt, as lifecycle does;
 * arbitrary C call stacks are not suspended.
 * A call to sched_wake with the same id makes all matching waiters runnable.
 *
 * @param thread    the thread to block.
 * @param oid       the object-id to block on.
 */
void sched_wait(thread_t* thread, uintptr_t oid);

/**
 * Wakes all threads that are blocking on a specific object-id.
 *
 * @param oid       the object-id to wake threads for.
 */
void sched_wake(uintptr_t oid);

/** Unlink one waiter and make it runnable; does not switch contexts. */
void sched_unblock(thread_t* thread);
/** Remove a thread's wait registration before termination or deletion. */
void sched_cancel_wait(thread_t* thread);

/** Queue an already terminated, non-current thread for deferred cleanup. */
void sched_terminate(thread_t* thread);

