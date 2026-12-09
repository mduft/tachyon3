/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once
#include "tachyon.h"
#include "uapi_abi.h"

struct _tag_process_t;
struct _tag_thread_t;
struct _tag_ipc_channel_t;

#define IPC_HANDLE_COUNT 16u
/** endpoint IDs index the per-process uint32_t provisioning mask */
#define IPC_ENDPOINT_LIMIT 32u

typedef ipc_status_t (*ipc_service_t)(ipc_message_t* message);

/** Kernel IPC service, contributed through the EXTP_IPC_SERVICE extension point. */
typedef struct {
    uint32_t endpoint;      /**< fixed ABI endpoint ID, unique and below IPC_ENDPOINT_LIMIT */
    ipc_service_t handler;  /**< validated kernel copy; may park and return IpcWouldBlock */
    bool bootstrap;         /**< provisioned to every new process */
} ipc_service_desc_t;

/** Callback type for EXTP_IPC_SERVICE extensions. */
typedef ipc_service_desc_t const* (*ipc_service_extp)(void);

typedef struct {
    struct _tag_ipc_channel_t* channel;
    uintptr_t generation;
    unsigned int side;
} ipc_handle_t;

void ipc_init(void);
void ipc_process_init(struct _tag_process_t* process);
bool ipc_grant(struct _tag_process_t* process, unsigned int endpoint);
void ipc_process_destroy(struct _tag_process_t* process);
void ipc_thread_cancel(struct _tag_thread_t* thread);
/** Complete a woken operation in the target address space, or park again. */
bool ipc_resume(struct _tag_thread_t* thread);
