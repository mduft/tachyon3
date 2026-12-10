/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once

/** ABI version required by application bundle headers. */
#define USER_ABI_VERSION 3u

#define IPC_MESSAGE_VERSION 1u /**< Version of ipc_message_t and ipc_open_t. */
#define IPC_INLINE_MAX 511u    /**< Maximum inline message payload in bytes. */
#define IPC_NAME_MAX 63u       /**< Maximum channel or start-request name, excluding NUL. */
#define IPC_VFS_PATH_MAX 255u  /**< Maximum absolute VFS path bytes, excluding NUL. */
#define IPC_QUEUE_DEPTH 8u     /**< Messages buffered in each channel direction. */
#define IPC_NONBLOCK 1u        /**< Return IpcWouldBlock instead of parking. */

/** Native 64-bit word used for user-visible syscall arguments and values. */
typedef unsigned long long uapi_word_t;

/**
 * Syscall selectors passed to uapi_desc_t::syscall.
 *
 * Channel and service arguments use the request structures below. The syscall
 * return value is an ipc_status_t for IPC calls and a process ID for
 * SysProcessId. SysSchedule, SysYield and SysThrExit control the calling thread.
 */
typedef enum {
    SysSchedule,  /**< Enter the scheduler. */
    SysYield,     /**< Yield the calling thread's remaining timeslice. */
    SysThrExit,   /**< Terminate the calling thread. */
    SysIpcCall,   /**< Call a kernel endpoint: endpoint ID, ipc_message_t pointer. */
    SysProcessId, /**< Return the calling process's ID. */
    SysIpcCreate, /**< Create a named channel: ipc_open_t pointer. */
    SysIpcOpen,   /**< Open a named channel: ipc_open_t pointer. */
    SysIpcSend,   /**< Send on a channel: handle, ipc_io_t pointer. */
    SysIpcRecv,   /**< Receive on a channel: handle, ipc_io_t pointer. */
    SysIpcClose,  /**< Close a channel: handle. */
} syscall_t;

/**
 * Kernel service endpoint IDs. Access is explicitly granted per process;
 * knowing an ID does not grant permission to invoke it.
 */
typedef enum {
    IpcEndpointLog = 1,     /**< Log service. */
    IpcEndpointTime = 2,    /**< Uptime service. */
    IpcEndpointProcess = 3, /**< Process launch and bootstrap wait service. */
    IpcEndpointConsole = 4, /**< Interactive console service. */
    IpcEndpointPower = 5,   /**< Privileged machine power control service. */
    IpcEndpointVfs = 6,     /**< Read-only virtual filesystem service. */
} ipc_endpoint_t;

/** Status returned by kernel IPC operations. */
typedef enum {
    IpcOk = 0,          /**< Operation completed successfully. */
    IpcInvalidEndpoint, /**< Invalid handle or missing endpoint grant. */
    IpcInvalidMessage,  /**< Malformed request or invalid resumed buffer. */
    IpcUnsupported,     /**< Method is not supported by the endpoint. */
    IpcTooLarge,        /**< Name or inline payload exceeds the applicable limit. */
    IpcWouldBlock,      /**< Nonblocking operation cannot make progress. */
    IpcPeerClosed,      /**< Peer closed; receives report this after queued messages drain. */
    IpcAlreadyExists,   /**< Channel name is already published. */
    IpcNotFound,        /**< Requested channel or application bundle was not found. */
    IpcBusy,            /**< Channel already has a peer. */
    IpcNoResources,     /**< Allocation or handle representation exhausted. */
    IpcCancelled,       /**< A blocked operation was cancelled by closing its handle. */
    IpcEndOfDirectory,  /**< Directory listing index is past its last child. */
} ipc_status_t;

/** Log methods; method IDs are interpreted within their endpoint. */
typedef enum {
    IpcLogWrite = 1, /**< Write data[0..length), with the log level in value. */
} ipc_log_method_t;

/** Time service methods. */
typedef enum {
    IpcTimeUptime = 1, /**< Return uptime in microseconds in value; length must be zero. */
} ipc_time_method_t;

/** Process service methods. */
typedef enum {
    IpcProcessStart = 1,             /**< Start without grants; data is the unterminated name. */
    IpcProcessWaitOthers = 2,        /**< Wait until no other user process remains. */
    IpcProcessStartWithServices = 3, /**< Start a bundle with explicitly delegated services. */
    IpcProcessWait = 4,              /**< Wait for and consume a direct child's completion; value is its PID. */
} ipc_process_method_t;

/** Console service methods. */
typedef enum {
    IpcConsoleRead = 1,  /**< Read one character into value, blocking if necessary. */
    IpcConsoleWrite = 2, /**< Write data[0..length) to the display. */
} ipc_console_method_t;

/** Power service methods. */
typedef enum {
    IpcPowerOff = 1, /**< Power off after all user processes exit. */
    IpcPowerReboot = 2, /**< Reboot after all user processes exit. */
} ipc_power_method_t;

/** Read-only VFS service methods; handles are private to the calling process. */
typedef enum {
    IpcVfsList = 1,  /**< NUL-terminated absolute path in data, index in value.
                     * Reply is a NUL-terminated child name; IpcEndOfDirectory at end. */
    IpcVfsOpen = 2,  /**< NUL-terminated absolute path; returns a handle in value. */
    IpcVfsRead = 3,  /**< Handle in value, requested byte count (uapi_word_t) in data.
                     * Reply data contains length bytes; zero length is EOF. */
    IpcVfsSeek = 4,  /**< Handle in value; ipc_vfs_seek_t in data; position in value. */
    IpcVfsClose = 5, /**< Handle in value, empty payload; invalidates the handle. */
} ipc_vfs_method_t;

/** Bases for a read-only VFS seek. Seeking outside the file is rejected. */
typedef enum { IpcVfsStart, IpcVfsCurrent, IpcVfsEnd } ipc_vfs_whence_t;

/** Payload of IpcVfsSeek. The offset is a signed byte displacement. */
typedef struct {
    long long offset;
    uapi_word_t whence;
} ipc_vfs_seek_t;

/**
 * Versioned inline IPC message. The interpretation of method and value
 * depends on the endpoint or channel protocol. A kernel service call copies
 * the header back on success; services opting into reply payloads also copy
 * data[0..length). The caller must provide writable space for those bytes.
 */
typedef struct {
    uapi_word_t version;                /**< Must be IPC_MESSAGE_VERSION. */
    uapi_word_t method;                 /**< Endpoint-specific method or channel message type. */
    uapi_word_t length;                 /**< Number of valid payload bytes. */
    uapi_word_t value;                  /**< Endpoint-specific request or response value. */
    unsigned char data[IPC_INLINE_MAX]; /**< Inline request or channel payload. */
} ipc_message_t;

/**
 * Prefix of an IpcProcessStartWithServices payload.
 *
 * The fixed-size name field contains a nonempty NUL-terminated name. The
 * entire field is followed by zero or more little-endian uapi_word_t endpoint
 * IDs; message.length determines the number of IDs. The kernel accepts only
 * services already granted to the calling process.
 */
typedef struct {
    char name[IPC_NAME_MAX + 1]; /**< Bundle name, including terminator. */
} ipc_process_start_services_t;

/** Input and output of SysIpcCreate and SysIpcOpen. */
typedef struct {
    uapi_word_t version;          /**< Must be IPC_MESSAGE_VERSION. */
    uapi_word_t handle;           /**< Process-local channel handle returned on success. */
    char name[IPC_NAME_MAX + 1]; /**< NUL-terminated rendezvous name. */
} ipc_open_t;

/** Input to SysIpcSend or output from SysIpcRecv, with operation flags. */
typedef struct {
    uapi_word_t flags;     /**< Zero or IPC_NONBLOCK. */
    ipc_message_t message; /**< Message to send or successfully received message. */
} ipc_io_t;

/** Severity accepted by the log service and UAPI log function. */
typedef enum {
    Fatal = 0, /**< Unrecoverable error. */
    Error,     /**< Recoverable error. */
    Warning,   /**< Suspicious condition or possible error. */
    Info,      /**< Information of interest to the user. */
    Debug,     /**< Kernel development diagnostics. */
    Trace,     /**< Detailed kernel development diagnostics. */
} log_level_t;

/**
 * Read-only function table passed to a user thread's entry point. The log and
 * uptime helpers require the corresponding kernel service grants.
 */
typedef struct _tag_uapi_desc_t {
    uapi_word_t (*syscall)(syscall_t, uapi_word_t, uapi_word_t); /**< Invoke a syscall. */
    ipc_status_t (*log)(log_level_t, char const*);               /**< Log NUL-terminated text. */
    ipc_status_t (*uptime)(uapi_word_t*);                        /**< Write uptime in microseconds. */
} uapi_desc_t;
