/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once

#define USER_ABI_VERSION 2u

#define IPC_MESSAGE_VERSION 1u
#define IPC_INLINE_MAX 511u
#define IPC_NAME_MAX 63u
#define IPC_QUEUE_DEPTH 8u
#define IPC_NONBLOCK 1u

typedef unsigned long long uapi_word_t;

typedef enum {
    SysSchedule,
    SysYield,
    SysThrExit,
    SysIpcCall,
    SysProcessId,
    SysIpcCreate,
    SysIpcOpen,
    SysIpcSend,
    SysIpcRecv,
    SysIpcClose,
} syscall_t;

/* Bootstrap endpoints are provisioned according to process policy. */
typedef enum {
    IpcEndpointLog = 1,
    IpcEndpointTime = 2,
    IpcEndpointProcess = 3,
} ipc_endpoint_t;

typedef enum {
    IpcOk = 0,
    IpcInvalidEndpoint,
    IpcInvalidMessage,
    IpcUnsupported,
    IpcTooLarge,
    IpcWouldBlock,
    IpcPeerClosed,
    IpcAlreadyExists,
    IpcNotFound,
    IpcBusy,
    IpcNoResources,
    IpcCancelled,
} ipc_status_t;

typedef enum {
    IpcLogWrite = 1,
    IpcTimeUptime = 1,
    IpcProcessStart = 1,
    IpcProcessWaitOthers = 2,
} ipc_method_t;

typedef struct {
    uapi_word_t version;
    uapi_word_t method;
    uapi_word_t length;
    uapi_word_t value;
    unsigned char data[IPC_INLINE_MAX];
} ipc_message_t;

typedef struct {
    uapi_word_t version;
    uapi_word_t handle;
    char name[IPC_NAME_MAX + 1];
} ipc_open_t;

typedef struct {
    uapi_word_t flags;
    ipc_message_t message;
} ipc_io_t;

typedef enum {
    Fatal = 0,
    Error,
    Warning,
    Info,
    Debug,
    Trace,
} log_level_t;

typedef struct _tag_uapi_desc_t {
    uapi_word_t (*syscall)(syscall_t, uapi_word_t, uapi_word_t);
    ipc_status_t (*log)(log_level_t, char const*);
    ipc_status_t (*uptime)(uapi_word_t*);
} uapi_desc_t;
