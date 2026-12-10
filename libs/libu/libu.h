/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once
#include <uapi_abi.h>

/**
 * Get the read-only UAPI function table supplied at thread startup.
 *
 * @return the startup descriptor; valid for the lifetime of the process.
 */
uapi_desc_t const* udesc_get(void);

/**
 * Write an informational message through the log service.
 *
 * @param message   NUL-terminated text, at most IPC_INLINE_MAX bytes.
 * @return          IPC status; requires a log service grant.
 */
ipc_status_t ulog(char const* message);

/**
 * Get the calling process ID.
 *
 * @return process ID assigned by the kernel.
 */
uapi_word_t uprocess_id(void);

/**
 * Read the kernel's elapsed uptime.
 *
 * @param result    receives microseconds on success; must be writable.
 * @return          IPC status; requires a time service grant.
 */
ipc_status_t uuptime(uapi_word_t* result);

/**
 * Start a named ramdisk bundle without granting it any kernel services.
 *
 * @param name  NUL-terminated bundle name.
 * @param pid   receives the new process ID on success; unchanged on failure.
 * @return      IPC status; requires a process service grant.
 */
ipc_status_t uprocess_start(char const* name, uapi_word_t* pid);

/**
 * Start a bundle and delegate selected kernel-service grants to it.
 *
 * Every service must already be granted to the caller. The number of grants
 * in one request is limited by the inline message capacity; zero is allowed.
 *
 * @param name      NUL-terminated bundle name.
 * @param services  array of endpoint IDs, or NULL when count is zero.
 * @param count     number of endpoint IDs.
 * @param pid       receives the new process ID on success; unchanged on failure.
 * @return          IPC status; requires a process service grant.
 */
ipc_status_t uprocess_start_with_services(char const* name, uapi_word_t const* services,
                                          uapi_word_t count, uapi_word_t* pid);

/**
 * Block until no other user process remains.
 *
 * This is a system-wide bootstrap wait, not a child wait or exit notification.
 *
 * @return IPC status; requires a process service grant.
 */
ipc_status_t uprocess_wait_others(void);

/**
 * Wait for a direct child to be reaped, consuming its completion record.
 *
 * The child may already have exited. Only one successful wait is allowed;
 * no exit status is available. Simultaneous waiters compete for the same
 * record. Records not consumed are released when the caller's process exits.
 * The process service grant is required.
 *
 * @param pid   PID returned by a successful start from this process.
 * @return      IpcOk, IpcNotFound for a non-child or consumed record, or an IPC error.
 */
ipc_status_t uprocess_wait(uapi_word_t pid);

/**
 * Read one character from the shared PS/2 console, waiting when input is empty.
 * Concurrent readers compete for input.
 *
 * @param character writable destination, updated only on success.
 * @return IPC status; requires a console service grant. IpcNoResources means
 *         input overflowed and queued characters were discarded.
 */
ipc_status_t uconsole_read(char* character);

/**
 * Write a NUL-terminated string directly to the shared console display. Each
 * call is serialized against other display writes, including kernel logs.
 *
 * @param text string containing at most IPC_INLINE_MAX bytes.
 * @return IPC status; requires a console service grant.
 */
ipc_status_t uconsole_write(char const* text);

/**
 * Request machine power-off or reboot after all user processes exit.
 *
 * A successful request does not terminate any process. The caller and other
 * user processes must exit before the kernel performs the requested operation.
 *
 * @param reboot true for reboot, false for power-off.
 * @return IPC status; requires a power grant. IpcUnsupported indicates an
 *         unsupported machine; IpcBusy means a request is already pending.
 */
ipc_status_t upower_request(int reboot);

/**
 * Publish the creator side of a named, bidirectional channel.
 *
 * Names are bootstrap rendezvous, not authorization: any process knowing the
 * name can claim the peer side. Closing the creator withdraws the name.
 *
 * @param name      NUL-terminated name of at most IPC_NAME_MAX bytes.
 * @param handle    receives the process-local handle on success.
 * @return          IPC status, including IpcAlreadyExists for a published name.
 */
ipc_status_t uipc_create(char const* name, uapi_word_t* handle);

/**
 * Claim the peer side of a published channel.
 *
 * A channel has at most one peer. Names do not provide authorization.
 *
 * @param name      NUL-terminated rendezvous name.
 * @param handle    receives the process-local handle on success.
 * @return          IPC status, including IpcNotFound or IpcBusy.
 */
ipc_status_t uipc_open(char const* name, uapi_word_t* handle);

/**
 * Send one inline message to the channel peer.
 *
 * A blocking send snapshots the message before parking. Set IPC_NONBLOCK to
 * return IpcWouldBlock when the peer queue is full.
 *
 * @param handle    process-local channel handle.
 * @param message   readable message with a valid version and payload length.
 * @param flags     zero or IPC_NONBLOCK.
 * @return          IPC status, including IpcPeerClosed if the peer has closed.
 */
ipc_status_t uipc_send(uapi_word_t handle, ipc_message_t const* message, uapi_word_t flags);

/**
 * Receive the next message in FIFO order.
 *
 * Accepted messages are drained before IpcPeerClosed is reported. Set
 * IPC_NONBLOCK to return IpcWouldBlock when no message is available.
 *
 * @param handle    process-local channel handle.
 * @param message   writable destination; updated only on success.
 * @param flags     zero or IPC_NONBLOCK.
 * @return          IPC status.
 */
ipc_status_t uipc_recv(uapi_word_t handle, ipc_message_t* message, uapi_word_t flags);

/**
 * Close a channel handle and cancel operations waiting on that handle.
 *
 * Closing wakes the peer and, for the creator, removes the rendezvous name.
 * Previously accepted messages remain available to the peer.
 *
 * @param handle    process-local channel handle.
 * @return          IPC status; stale or foreign handles are invalid.
 */
ipc_status_t uipc_close(uapi_word_t handle);
