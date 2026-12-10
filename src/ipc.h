/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once
#include "tachyon.h"
#include "uapi_abi.h"

struct _tag_process_t;
struct _tag_thread_t;

/**
 * Handle a call to a kernel IPC service.
 *
 * The message is a validated kernel-owned copy of the caller's header and
 * inline request data. On success, the header is copied back to user space;
 * inline reply bytes are also copied back for descriptors with reply_payload.
 *
 * A handler may register the current thread with sched_wait() and return
 * IpcWouldBlock. It is called again with the saved message after a wake; its
 * C stack does not persist across the wait. The condition check and wait
 * registration must be performed with interrupts disabled.
 *
 * @param message   request and in-place response; reply length must not exceed
 *                  IPC_INLINE_MAX and every reply payload byte must be initialized.
 * @return          IpcOk, IpcWouldBlock when parked, or a service error.
 */
typedef ipc_status_t (*ipc_service_t)(ipc_message_t* message);

/**
 * Kernel IPC service contributed through EXTP_IPC_SERVICE.
 *
 * Endpoint IDs are fixed ABI values; zero and duplicate IDs are invalid.
 * Descriptors and handlers must remain valid for the kernel's lifetime.
 */
typedef struct {
    uint32_t endpoint;      /**< unique nonzero ABI endpoint ID. */
    ipc_service_t handler;  /**< handler for calls to this endpoint. */
    bool reply_payload;     /**< Copy inline reply bytes on success; false by default. */
} ipc_service_desc_t;

/**
 * Supply a service descriptor to the IPC extension point.
 *
 * @return descriptor for the service; it must not be NULL.
 */
typedef ipc_service_desc_t const* (*ipc_service_extp)(void);

/**
 * Collect kernel service extensions and register IPC syscall handlers.
 *
 * Requires the kernel heap and interrupt dispatcher to be initialized; call
 * before creating user processes. Invalid or duplicate services are fatal.
 */
void ipc_init(void);

/**
 * Grant a registered kernel service to a process.
 *
 * The caller is responsible for serializing changes to the process's grants.
 *
 * @param process   process receiving the grant.
 * @param endpoint  registered service endpoint ID.
 * @return          true on success, false for an invalid endpoint, process, or
 *                  allocation failure.
 */
bool ipc_grant(struct _tag_process_t* process, unsigned int endpoint);

/**
 * Check whether a process has a kernel service grant.
 *
 * @param process   process to inspect.
 * @param endpoint  service endpoint ID.
 * @return          true if granted, otherwise false.
 */
bool ipc_has_access(struct _tag_process_t const* process, uintptr_t endpoint);

/**
 * Close a process's channel handles and release its IPC allocations.
 *
 * Called during process teardown after its threads have been removed. Closing
 * handles wakes affected peers and withdraws any names owned by the process.
 *
 * @param process   process whose IPC state is being destroyed.
 */
void ipc_process_destroy(struct _tag_process_t* process);

/**
 * Clear a thread's saved IPC continuation during cancellation or teardown.
 *
 * This alone does not remove a scheduler wait or wake the thread.
 *
 * @param thread    thread whose continuation is discarded.
 */
void ipc_thread_cancel(struct _tag_thread_t* thread);

/**
 * Resume a woken IPC operation after switching to its process address space.
 *
 * A pending user buffer is revalidated before writing. If the operation is
 * still blocked, the thread is registered to wait again; no kernel C stack
 * is retained across the wait.
 *
 * @param thread    selected thread with a saved IPC operation, if any.
 * @return          true if ready to run, false if parked again.
 */
bool ipc_resume(struct _tag_thread_t* thread);
