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
 * Requires an interrupt continuation, disabled interrupts and kernel handoff
 * ownership. Does not override remote termination already requested.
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
 * Serialized internally. A selected thread is never duplicated in a ready
 * queue. Callers own the thread lifetime across scheduler API calls.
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

/**
 * Remove a terminated thread from the deferred cleanup queue.
 *
 * A thread is queued only after the scheduler has selected a successor, so
 * the lifecycle worker can reap it after its old interrupt handler returns.
 *
 * @return          one queued thread, or NULL if the queue is empty.
 */
thread_t* sched_take_terminated(void);

/**
 * Register the lifecycle worker responsible for deferred cleanup.
 *
 * @param thread    lifecycle thread, already registered with the scheduler.
 */
void sched_set_lifecycle(thread_t* thread);

/**
 * Park the current lifecycle thread while the cleanup queue is empty.
 *
 * Must be called by the lifecycle worker; enters through a scheduling
 * interrupt so the kernel C stack is not suspended across a switch.
 */
void sched_lifecycle_wait(void);

/**
 * Register a wait with interrupts disabled, in the same critical section
 * as the condition check. This does not switch contexts: a blocking syscall
 * must save its continuation and call sched_schedule before returning.
 * Kernel threads must enter a scheduling interrupt, as lifecycle does;
 * arbitrary C call stacks are not suspended.
 * A call to sched_wake with the same id makes all matching waiters runnable.
 * Hold a shared-kernel scope across the condition check and registration,
 * and complete that scope before entering the scheduling interrupt.
 *
 * @param thread    runnable or already waiting thread to block.
 * @param oid       the object-id to block on.
 */
void sched_wait(thread_t* thread, uintptr_t oid);

/**
 * Wakes all threads that are blocking on a specific object-id.
 *
 * @param oid       the object-id to wake threads for.
 */
void sched_wake(uintptr_t oid);

/**
 * Remove a thread's wait registration and make it runnable.
 *
 * Does nothing if the thread is not waiting; does not switch contexts.
 * A remotely running thread remains owned by that CPU, not queued elsewhere.
 *
 * @param thread    thread to unblock.
 */
void sched_unblock(thread_t* thread);

/**
 * Remove a thread's wait registration before termination or deletion.
 *
 * This does not make the thread runnable or switch contexts.
 *
 * @param thread    thread whose wait should be removed.
 */
void sched_cancel_wait(thread_t* thread);

/**
 * Queue an already terminated, non-current thread for deferred cleanup.
 *
 * @param thread    thread in Exited or Aborting state, not selected on any CPU.
 */
void sched_terminate(thread_t* thread);

