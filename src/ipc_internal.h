/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once

#include "ipc.h"

/** Bytes preceding the inline payload in ipc_message_t. */
#define IPC_MESSAGE_HEADER_SIZE __builtin_offsetof(ipc_message_t, data)

/**
 * Validate a copied message header without inspecting its payload.
 *
 * @param message   kernel-accessible message whose header has been copied.
 * @return          IpcOk, IpcInvalidMessage for the version, or IpcTooLarge.
 */
static inline ipc_status_t ipc_message_validate(ipc_message_t const* message) {
    if(message->version != IPC_MESSAGE_VERSION)
        return IpcInvalidMessage;
    if(message->length > IPC_INLINE_MAX)
        return IpcTooLarge;
    return IpcOk;
}

/**
 * Check every page of a user range in the current address space.
 *
 * @param address   first user address.
 * @param length    number of bytes; zero is always valid.
 * @param writable  require user write access as well as read access.
 * @return          true when the entire range is accessible and does not wrap.
 */
bool ipc_user_range(uintptr_t address, size_t length, bool writable);

/**
 * Report an invalid initial IPC user pointer and abort the current thread.
 *
 * @return IpcInvalidMessage for the syscall's saved result.
 */
ipc_status_t ipc_bad_pointer(void);

/** Register all EXTP_IPC_SERVICE contributions; called once by ipc_init(). */
void ipc_service_init(void);

/**
 * Dispatch a kernel service call from a syscall.
 *
 * Validates access and the user request before invoking the service. A
 * blocking handler saves a continuation; the caller must schedule if one
 * was installed.
 *
 * @param call      syscall selector, unused by this handler.
 * @param endpoint  service endpoint ID.
 * @param address   user pointer to the request and response; payload-reply
 *                  services also require writable space for the reply bytes.
 * @return          IPC status for the syscall.
 */
uintptr_t ipc_service_call(syscall_t call, uintptr_t endpoint, uintptr_t address);

/**
 * Retry a parked service call in the selected process's address space.
 *
 * @param thread    thread owning the saved request and user buffer.
 * @param status    receives the result if the call completes.
 * @return          true on completion, false if the thread is parked again.
 */
bool ipc_service_resume(struct _tag_thread_t* thread, ipc_status_t* status);

/**
 * Release the service grants owned by a process during IPC teardown.
 *
 * @param process   process whose grants are being discarded.
 */
void ipc_service_process_destroy(struct _tag_process_t* process);

/**
 * Create or join a named channel for the current process.
 *
 * @param create    true to publish the creator side, false to join the peer.
 * @param address   user pointer to a writable ipc_open_t request.
 * @return          IPC status; a successful request receives a local handle.
 */
ipc_status_t ipc_channel_open(bool create, uintptr_t address);

/**
 * Start a channel send or receive from a syscall.
 *
 * The request is validated before use. If a blocking operation cannot
 * complete, the thread's continuation is saved and its wait registered;
 * the caller must schedule before returning to user space.
 *
 * @param thread    calling thread.
 * @param send      true for send, false for receive.
 * @param handle    process-local channel handle.
 * @param address   user pointer to the ipc_io_t request.
 * @return          IPC status; IpcWouldBlock can mean parked or nonblocking.
 */
ipc_status_t ipc_channel_io(struct _tag_thread_t* thread, bool send,
                            uintptr_t handle, uintptr_t address);

/**
 * Close one channel handle, cancel its waiters, and wake its peer.
 *
 * @param process   owner of the handle.
 * @param value     process-local handle value.
 * @return          IpcOk or IpcInvalidEndpoint for an invalid handle.
 */
ipc_status_t ipc_channel_close(struct _tag_process_t* process, uintptr_t value);

/**
 * Retry a parked channel operation in the selected process's address space.
 *
 * @param thread    thread owning the saved operation.
 * @param status    receives the result if the operation completes.
 * @return          true on completion, false if the thread is parked again.
 */
bool ipc_channel_resume(struct _tag_thread_t* thread, ipc_status_t* status);

/**
 * Close all channel handles owned by a process and free its handle table.
 *
 * @param process   process being torn down.
 */
void ipc_channel_process_destroy(struct _tag_process_t* process);
