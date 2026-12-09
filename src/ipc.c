/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */

#include "ipc.h"
#include "syscall.h"
#include "process.h"
#include "thread.h"
#include "vmem.h"
#include "spc.h"
#include "mem.h"
#include "log.h"
#include "extp.h"
#include "sched.h"
#include "kheap.h"
#include "string.h"

#define IPC_CHANNEL_LIMIT 32u
#define IPC_HANDLE_BASE 16u

typedef struct {
    ipc_message_t messages[IPC_QUEUE_DEPTH];
    unsigned int head;
    unsigned int count;
} ipc_queue_t;

typedef struct _tag_ipc_channel_t {
    struct _tag_ipc_channel_t* next;
    char name[IPC_NAME_MAX + 1];
    bool joined;
    bool closed[2];
    ipc_queue_t queues[2];
} ipc_channel_t;

static ipc_channel_t* channels;
static unsigned int channel_count;

static ipc_service_t services[IPC_ENDPOINT_LIMIT];
static uint32_t bootstrap_endpoints;

void ipc_process_init(process_t* process) {
    process->ipc_endpoints = bootstrap_endpoints;
}

bool ipc_grant(process_t* process, unsigned int endpoint) {
    if(!process || endpoint >= IPC_ENDPOINT_LIMIT || !services[endpoint])
        return false;
    process->ipc_endpoints |= 1u << endpoint;
    return true;
}

static bool ipc_user_range(uintptr_t address, size_t length, bool writable) {
    if(!length)
        return true;
    if(address > (uintptr_t)-1 - (length - 1))
        return false;
    uintptr_t last = address + length - 1;
    spc_t space = spc_current();
    for(;;) {
        if(writable ? !vmem_user_writable(space, address) : !vmem_user_readable(space, address))
            return false;
        if((address >> 12) == (last >> 12))
            return true;
        address = (address & ~(uintptr_t)0xfff) + 0x1000;
    }
}

static ipc_status_t ipc_bad_pointer(void) {
    error("invalid IPC message pointer\n");
    thr_abort(thr_current());
    return IpcInvalidMessage;
}

static uintptr_t ipc_call(syscall_t call, uintptr_t endpoint, uintptr_t address) {
    (void)call;
    process_t* process = thr_current()->parent;
    if(endpoint >= IPC_ENDPOINT_LIMIT || !services[endpoint] ||
       !(process->ipc_endpoints & (1u << endpoint)))
        return IpcInvalidEndpoint;

    size_t header_size = __builtin_offsetof(ipc_message_t, data);
    if(!ipc_user_range(address, header_size, true))
        return ipc_bad_pointer();
    ipc_message_t message;
    memcpy(&message, (void const*)address, header_size);
    if(message.version != IPC_MESSAGE_VERSION)
        return IpcInvalidMessage;
    if(message.length > IPC_INLINE_MAX)
        return IpcTooLarge;
    if(message.length) {
        if(address > (uintptr_t)-1 - header_size ||
           !ipc_user_range(address + header_size, message.length, false))
            return ipc_bad_pointer();
        memcpy(message.data, (void const*)(address + header_size), message.length);
    }
    ipc_status_t status = services[endpoint](&message);
    thread_t* thread = thr_current();
    if(thread->state == Waiting) {
        if(status != IpcWouldBlock)
            fatal("blocked IPC service returned unexpected status\n");
        thread->ipc_operation = SysIpcCall;
        thread->ipc_handle = endpoint;
        thread->ipc_buffer = address;
        memcpy(&thread->ipc_message, &message, header_size + message.length);
        return status;
    }
    if(status == IpcOk)
        memcpy((void*)address, &message, header_size);
    return status;
}

static ipc_handle_t* handle_get(process_t* process, uintptr_t value) {
    unsigned int slot = value & 0xff;
    if(slot < IPC_HANDLE_BASE || slot >= IPC_HANDLE_BASE + IPC_HANDLE_COUNT)
        return NULL;
    ipc_handle_t* handle = &process->ipc_handles[slot - IPC_HANDLE_BASE];
    if(!handle->channel || handle->generation != (value >> 8))
        return NULL;
    return handle;
}

static ipc_handle_t* handle_slot(process_t* process) {
    for(size_t i = 0; i < IPC_HANDLE_COUNT; ++i)
        if(!process->ipc_handles[i].channel)
            return &process->ipc_handles[i];
    return NULL;
}

static uintptr_t handle_install(process_t* process, ipc_handle_t* slot,
                                ipc_channel_t* channel, unsigned int side) {
    slot->channel = channel;
    slot->side = side;
    slot->generation = ++process->ipc_generation;
    return (slot->generation << 8) | ((slot - process->ipc_handles) + IPC_HANDLE_BASE);
}

static ipc_status_t channel_open(bool create, uintptr_t address) {
    if(!ipc_user_range(address, sizeof(ipc_open_t), true))
        return ipc_bad_pointer();
    ipc_open_t request;
    memcpy(&request, (void const*)address, sizeof(request));
    if(request.version != IPC_MESSAGE_VERSION || !request.name[0])
        return IpcInvalidMessage;
    size_t length = 0;
    while(length < sizeof(request.name) && request.name[length])
        ++length;
    if(length == sizeof(request.name))
        return IpcTooLarge;
    process_t* process = thr_current()->parent;
    ipc_handle_t* slot = handle_slot(process);
    if(!slot || process->ipc_generation == ((uintptr_t)-1 >> 8))
        return IpcNoResources;
    ipc_channel_t* channel = channels;
    while(channel && (channel->closed[0] || strcmp(channel->name, request.name)))
        channel = channel->next;
    if(create) {
        if(channel)
            return IpcAlreadyExists;
        if(channel_count == IPC_CHANNEL_LIMIT)
            return IpcNoResources;
        channel = kheap_alloc(sizeof(*channel));
        if(!channel)
            return IpcNoResources;
        memset(channel, 0, sizeof(*channel));
        memcpy(channel->name, request.name, length + 1);
        channel->next = channels;
        channels = channel;
        ++channel_count;
    } else {
        if(!channel)
            return IpcNotFound;
        if(channel->joined)
            return IpcBusy;
        channel->joined = true;
    }
    request.handle = handle_install(process, slot, channel, create ? 0 : 1);
    memcpy((void*)address, &request, sizeof(request));
    return IpcOk;
}

static ipc_status_t channel_transfer(thread_t* thread, bool send) {
    ipc_handle_t* handle = handle_get(thread->parent, thread->ipc_handle);
    if(!handle)
        return IpcInvalidEndpoint;
    ipc_channel_t* channel = handle->channel;
    unsigned int peer = handle->side ^ 1u;
    ipc_queue_t* queue = &channel->queues[send ? peer : handle->side];
    if(send) {
        if(channel->closed[peer])
            return IpcPeerClosed;
        if(queue->count == IPC_QUEUE_DEPTH)
            return IpcWouldBlock;
        unsigned int tail = (queue->head + queue->count) % IPC_QUEUE_DEPTH;
        /* Do not copy uninitialized padding or unused payload bytes. */
        ipc_message_t* message = &queue->messages[tail];
        memset(message, 0, sizeof(*message));
        memcpy(message, &thread->ipc_message, __builtin_offsetof(ipc_message_t, data));
        memcpy(message->data, thread->ipc_message.data, thread->ipc_message.length);
        ++queue->count;
    } else {
        if(!queue->count)
            return channel->closed[peer] ? IpcPeerClosed : IpcWouldBlock;
        if(!ipc_user_range(thread->ipc_buffer, sizeof(ipc_io_t), true)) {
            error("invalid resumed IPC receive buffer\n");
            return IpcInvalidMessage;
        }
        uintptr_t address = thread->ipc_buffer + __builtin_offsetof(ipc_io_t, message);
        memcpy((void*)address, &queue->messages[queue->head], sizeof(ipc_message_t));
        queue->head = (queue->head + 1) % IPC_QUEUE_DEPTH;
        --queue->count;
    }
    sched_wake((uintptr_t)queue);
    return IpcOk;
}

static ipc_status_t channel_io(thread_t* thread, bool send, uintptr_t handle, uintptr_t address) {
    ipc_handle_t* entry = handle_get(thread->parent, handle);
    if(!entry)
        return IpcInvalidEndpoint;
    if(!ipc_user_range(address, sizeof(ipc_io_t), !send))
        return ipc_bad_pointer();
    uintptr_t flags;
    memcpy(&flags, (void const*)address, sizeof(flags));
    if(flags & ~IPC_NONBLOCK)
        return IpcInvalidMessage;
    thread->ipc_handle = handle;
    thread->ipc_buffer = address;
    if(send) {
        uintptr_t message = address + __builtin_offsetof(ipc_io_t, message);
        memcpy(&thread->ipc_message, (void const*)message,
               __builtin_offsetof(ipc_message_t, data));
        if(thread->ipc_message.version != IPC_MESSAGE_VERSION)
            return IpcInvalidMessage;
        if(thread->ipc_message.length > IPC_INLINE_MAX)
            return IpcTooLarge;
        memcpy(thread->ipc_message.data,
               (void const*)(message + __builtin_offsetof(ipc_message_t, data)),
               thread->ipc_message.length);
    }
    ipc_status_t status = channel_transfer(thread, send);
    if(status == IpcWouldBlock && !(flags & IPC_NONBLOCK)) {
        thread->ipc_operation = send ? SysIpcSend : SysIpcRecv;
        sched_wait(thread, (uintptr_t)&entry->channel->queues[send ? entry->side ^ 1u : entry->side]);
    }
    return status;
}

bool ipc_resume(thread_t* thread) {
    if(!thread->ipc_operation)
        return true;
    if(thread->ipc_operation == SysIpcCall) {
        size_t header_size = __builtin_offsetof(ipc_message_t, data);
        ipc_status_t status;
        if(!ipc_user_range(thread->ipc_buffer, header_size, true)) {
            status = IpcInvalidMessage;
        } else {
            status = services[thread->ipc_handle](&thread->ipc_message);
            if(thread->state == Waiting) {
                if(status != IpcWouldBlock)
                    fatal("blocked IPC service returned unexpected status\n");
                return false;
            }
            if(status == IpcOk)
                memcpy((void*)thread->ipc_buffer, &thread->ipc_message, header_size);
        }
        thread->ipc_operation = 0;
        thread->context->state.rax = status;
        return true;
    }
    bool send = thread->ipc_operation == SysIpcSend;
    ipc_status_t status = channel_transfer(thread, send);
    if(status == IpcWouldBlock) {
        ipc_handle_t* handle = handle_get(thread->parent, thread->ipc_handle);
        if(!handle)
            fatal("woken IPC operation lost its handle\n");
        sched_wait(thread, (uintptr_t)&handle->channel->queues[send ? handle->side ^ 1u : handle->side]);
        return false;
    }
    thread->ipc_operation = 0;
    thread->context->state.rax = status;
    return true;
}

void ipc_thread_cancel(thread_t* thread) {
    thread->ipc_operation = 0;
}

static ipc_status_t channel_close(process_t* process, uintptr_t value) {
    ipc_handle_t* handle = handle_get(process, value);
    if(!handle)
        return IpcInvalidEndpoint;
    ipc_channel_t* channel = handle->channel;
    channel->closed[handle->side] = true;
    if(!channel->joined)
        channel->closed[1] = true;
    handle->channel = NULL;
    for(list_node_t* node = list_begin(process->threads); node; node = node->next) {
        thread_t* thread = (thread_t*)node->data;
        if(thread->ipc_operation && thread->ipc_handle == value) {
            ipc_thread_cancel(thread);
            thread->context->state.rax = IpcCancelled;
            sched_unblock(thread);
        }
    }
    sched_wake((uintptr_t)&channel->queues[0]);
    sched_wake((uintptr_t)&channel->queues[1]);
    if(channel->closed[0] && channel->closed[1]) {
        ipc_channel_t** link = &channels;
        while(*link != channel)
            link = &(*link)->next;
        *link = channel->next;
        --channel_count;
        kheap_free(channel);
    }
    return IpcOk;
}

void ipc_process_destroy(process_t* process) {
    intr_disable();
    for(size_t i = 0; i < IPC_HANDLE_COUNT; ++i) {
        ipc_handle_t* handle = &process->ipc_handles[i];
        if(handle->channel)
            channel_close(process, (handle->generation << 8) | (i + IPC_HANDLE_BASE));
    }
    intr_enable(true);
}

static bool ipc_syscall_handler(interrupt_t* state) {
    syscall_t call = sysc_get_call(state);
    if(call == SysIpcCall) {
        sysc_call(state, ipc_call);
        if(state->ctx->thread->ipc_operation)
            sched_schedule();
        return true;
    }
    if(call < SysIpcCreate || call > SysIpcClose)
        return false;
    thread_t* thread = state->ctx->thread;
    uintptr_t first = state->ctx->state.rsi;
    uintptr_t second = state->ctx->state.rdx;
    ++thread->syscall;
    ipc_status_t status;
    switch(call) {
    case SysIpcCreate: status = channel_open(true, first); break;
    case SysIpcOpen:   status = channel_open(false, first); break;
    case SysIpcSend:   status = channel_io(thread, true, first, second); break;
    case SysIpcRecv:   status = channel_io(thread, false, first, second); break;
    case SysIpcClose:  status = channel_close(thread->parent, first); break;
    default:          status = IpcUnsupported; break;
    }
    state->ctx->state.rax = status;
    --thread->syscall;
    if(thread->ipc_operation)
        sched_schedule();
    return true;
}

static void ipc_service_register(char const* tag, extp_func_t func, char const* descr) {
    (void)tag;
    ipc_service_desc_t const* desc = ((ipc_service_extp)func)();
    if(!desc || !desc->handler || !desc->endpoint || desc->endpoint >= IPC_ENDPOINT_LIMIT)
        fatal("invalid IPC service: %s\n", descr);
    if(services[desc->endpoint])
        fatal("duplicate IPC endpoint %d: %s\n", desc->endpoint, descr);
    services[desc->endpoint] = desc->handler;
    if(desc->bootstrap)
        bootstrap_endpoints |= 1u << desc->endpoint;
    trace("IPC service %d: %s\n", desc->endpoint, descr);
}

void ipc_init(void) {
    extp_iterate(EXTP_IPC_SERVICE, ipc_service_register);
    intr_add(SYSC_INTERRUPT, ipc_syscall_handler);
}
