/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "tachyon.h"
#include "thread.h"
#include "list.h"
#include "spl.h"
#include "heap.h"
#include "stka.h"

struct _tag_ipc_handle_t;

/**
 * The descriptor of a process. Holds all relevant
 * information associated with it.
 */
typedef struct _tag_process_t {
    pid_t id;               /**< the process' unique id within the system */
    spc_t space;            /**< the root of the process' address space */
    priority_t priority;    /**< the process' priority */
    spinlock_t lock;        /**< a process lock, locked whenever the process is modified */
    tid_t ctid;             /**< the current thread id counter - each new thread gets ctid++ */
    uint8_t* ipc_endpoints; /**< endpoint-indexed kernel service grants. */
    size_t ipc_endpoint_count; /**< number of entries in ipc_endpoints. */
    struct _tag_ipc_handle_t* ipc_handles; /**< process-local channel handle table. */
    size_t ipc_handle_count; /**< number of slots in ipc_handles. */
    list_t* threads;        /**< the list of all currently alive threads */
    bool scheduled;         /**< A CPU is executing a thread in this address space. */
    uint32_t scheduled_cpu; /**< APIC ID of that CPU while scheduled is true. */
    heap_t heap;            /**< the process' heap for it's address space */
    stack_allocator_t* stka;/**< heap to allocate stack space from */
} process_t;

/**
 * The core process. This is the kernel's one and only process
 */
extern process_t* core;

/**
 * Creates a new process descriptor within the given
 * address space, and initializes memory management
 * for it.
 *
 * @attention the new process takes ownership of the
 *            given address space. This means the space
 *            is destroyed when the process exits.
 *
 * @param space     the address space used by the process.
 * @param priority  the process' priority for the scheduler.
 * @return the new process' descriptor.
 */
process_t* prc_new(spc_t space, priority_t priority);

/**
 * Frees any resources associated with a process.
 *
 * @param prc the process to delete
 * @return always NULL
 */
process_t* prc_destroy(process_t* prc);

/** Allow the lifecycle worker to begin shutdown after initial process creation. */
void prc_enable_shutdown(void);

/**
 * Atomically begin shutdown when enabled and only the kernel process remains.
 *
 * @return true if shutdown began and further process creation is prevented.
 */
bool prc_begin_shutdown(void);

/**
 * Count processes other than the kernel, including those being created or
 * destroyed.
 *
 * @return current number of user processes.
 */
size_t prc_user_count(void);

/**
 * Register the current user thread to wait while another user process exists.
 *
 * Interrupts must be disabled across the condition check and registration.
 * This does not switch contexts; a blocking syscall must save its
 * continuation and schedule. The count is system-wide, not a child count.
 *
 * @return true if registered to wait, false if no other user process remains.
 */
bool prc_wait_others(void);

/**
 * Retrieves the next valid thread-id for the given
 * process.
 *
 * @param prc   the process to get a free id for.
 * @return      the thread id.
 */
tid_t prc_next_tid(process_t* prc);

/**
 * Adds a thread to the process' thread list. This
 * should be called only by thread implementations.
 *
 * @param prc   the target process.
 * @param thr   the thread to add.
 */
void prc_add_thread(process_t* prc, thread_t* thr);

/**
 * Removes a thread from the given process' thread list.
 *
 * @param prc   the target process.
 * @param thr   the thread to remove.
 */
void prc_remove_thread(process_t* prc, thread_t* thr);
