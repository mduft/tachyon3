/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */

#include "ipc_internal.h"
#include "process.h"
#include "thread.h"
#include "sched.h"
#include "mem.h"
#include "log.h"
#include "kheap.h"
#include "string.h"

#define IPC_HANDLE_BASE 16u
#define IPC_HANDLE_INDEX_MAX ((uint32_t)-1)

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

typedef struct _tag_ipc_handle_t {
    ipc_channel_t* channel;
    uintptr_t generation;
    unsigned int side;
} ipc_handle_t;

static ipc_channel_t* channels;

static uintptr_t handle_value(process_t const* process, ipc_handle_t const* slot) {
    return (slot->generation << 32) | ((slot - process->ipc_handles) + IPC_HANDLE_BASE);
}

static ipc_handle_t* handle_get(process_t* process, uintptr_t value) {
    uint32_t slot = (uint32_t)value;
    if(slot < IPC_HANDLE_BASE || (size_t)(slot - IPC_HANDLE_BASE) >= process->ipc_handle_count)
        return NULL;
    ipc_handle_t* handle = &process->ipc_handles[slot - IPC_HANDLE_BASE];
    if(!handle->channel || handle->generation != (value >> 32))
        return NULL;
    return handle;
}

static ipc_handle_t* handle_slot(process_t* process) {
    /* Retire a slot before its generation wraps and revives stale handles. */
    for(size_t i = 0; i < process->ipc_handle_count; ++i)
        if(!process->ipc_handles[i].channel && process->ipc_handles[i].generation < IPC_HANDLE_INDEX_MAX)
            return &process->ipc_handles[i];
    size_t old_count = process->ipc_handle_count;
    size_t max_count = (size_t)IPC_HANDLE_INDEX_MAX - IPC_HANDLE_BASE + 1;
    if(old_count >= max_count)
        return NULL;
    size_t count = old_count ? old_count * 2 : 8;
    if(count > max_count)
        count = max_count;
    if(count > (size_t)-1 / sizeof(*process->ipc_handles))
        return NULL;
    ipc_handle_t* handles = kheap_realloc(process->ipc_handles, count * sizeof(*handles));
    if(!handles)
        return NULL;
    memset(handles + old_count, 0, (count - old_count) * sizeof(*handles));
    process->ipc_handles = handles;
    process->ipc_handle_count = count;
    return &handles[old_count];
}

static uintptr_t handle_install(process_t* process, ipc_handle_t* slot,
                                ipc_channel_t* channel, unsigned int side) {
    slot->channel = channel;
    slot->side = side;
    ++slot->generation;
    return handle_value(process, slot);
}

static ipc_channel_t* channel_find(char const* name) {
    ipc_channel_t* channel = channels;
    while(channel && (channel->closed[0] || strcmp(channel->name, name)))
        channel = channel->next;
    return channel;
}

static ipc_status_t channel_acquire(char const* name, size_t length, bool create,
                                    ipc_channel_t** result) {
    ipc_channel_t* channel = channel_find(name);
    if(create) {
        if(channel)
            return IpcAlreadyExists;
        channel = kheap_alloc(sizeof(*channel));
        if(!channel)
            return IpcNoResources;
        memset(channel, 0, sizeof(*channel));
        memcpy(channel->name, name, length + 1);
        channel->next = channels;
        channels = channel;
    } else {
        if(!channel)
            return IpcNotFound;
        if(channel->joined)
            return IpcBusy;
        channel->joined = true;
    }
    *result = channel;
    return IpcOk;
}

ipc_status_t ipc_channel_open(bool create, uintptr_t address) {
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
    if(!slot)
        return IpcNoResources;
    ipc_channel_t* channel;
    ipc_status_t status = channel_acquire(request.name, length, create, &channel);
    if(status != IpcOk)
        return status;
    request.handle = handle_install(process, slot, channel, create ? 0 : 1);
    memcpy((void*)address, &request, sizeof(request));
    return IpcOk;
}

static ipc_queue_t* channel_queue(ipc_handle_t const* handle, bool send) {
    return &handle->channel->queues[send ? handle->side ^ 1u : handle->side];
}

static ipc_status_t channel_send(thread_t* thread, ipc_handle_t* handle, ipc_queue_t* queue) {
    if(handle->channel->closed[handle->side ^ 1u])
        return IpcPeerClosed;
    if(queue->count == IPC_QUEUE_DEPTH)
        return IpcWouldBlock;
    unsigned int tail = (queue->head + queue->count) % IPC_QUEUE_DEPTH;
    ipc_message_t* message = &queue->messages[tail];
    /* Do not copy uninitialized padding or unused payload bytes. */
    memset(message, 0, sizeof(*message));
    memcpy(message, &thread->ipc_message, IPC_MESSAGE_HEADER_SIZE);
    memcpy(message->data, thread->ipc_message.data, thread->ipc_message.length);
    ++queue->count;
    return IpcOk;
}

static ipc_status_t channel_receive(thread_t* thread, ipc_handle_t* handle, ipc_queue_t* queue) {
    if(!queue->count)
        return handle->channel->closed[handle->side ^ 1u] ? IpcPeerClosed : IpcWouldBlock;
    if(!ipc_user_range(thread->ipc_buffer, sizeof(ipc_io_t), true)) {
        error("invalid resumed IPC receive buffer\n");
        return IpcInvalidMessage;
    }
    uintptr_t address = thread->ipc_buffer + __builtin_offsetof(ipc_io_t, message);
    memcpy((void*)address, &queue->messages[queue->head], sizeof(ipc_message_t));
    queue->head = (queue->head + 1) % IPC_QUEUE_DEPTH;
    --queue->count;
    return IpcOk;
}

static ipc_status_t channel_transfer(thread_t* thread, bool send) {
    ipc_handle_t* handle = handle_get(thread->parent, thread->ipc_handle);
    if(!handle)
        return IpcInvalidEndpoint;
    ipc_queue_t* queue = channel_queue(handle, send);
    ipc_status_t status = send ? channel_send(thread, handle, queue) :
                                 channel_receive(thread, handle, queue);
    if(status == IpcOk)
        sched_wake((uintptr_t)queue);
    return status;
}

static void channel_wait(thread_t* thread, ipc_handle_t* handle, bool send) {
    sched_wait(thread, (uintptr_t)channel_queue(handle, send));
}

static ipc_status_t channel_snapshot(thread_t* thread, uintptr_t address) {
    /* A resumed send uses this snapshot, not user memory or a suspended C stack. */
    uintptr_t message = address + __builtin_offsetof(ipc_io_t, message);
    memcpy(&thread->ipc_message, (void const*)message, IPC_MESSAGE_HEADER_SIZE);
    ipc_status_t status = ipc_message_validate(&thread->ipc_message);
    if(status != IpcOk)
        return status;
    memcpy(thread->ipc_message.data, (void const*)(message + IPC_MESSAGE_HEADER_SIZE),
           thread->ipc_message.length);
    return IpcOk;
}

ipc_status_t ipc_channel_io(thread_t* thread, bool send, uintptr_t handle, uintptr_t address) {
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
        ipc_status_t status = channel_snapshot(thread, address);
        if(status != IpcOk)
            return status;
    }
    ipc_status_t status = channel_transfer(thread, send);
    if(status == IpcWouldBlock && !(flags & IPC_NONBLOCK)) {
        thread->ipc_operation = send ? SysIpcSend : SysIpcRecv;
        channel_wait(thread, entry, send);
    }
    return status;
}

bool ipc_channel_resume(thread_t* thread, ipc_status_t* status) {
    bool send = thread->ipc_operation == SysIpcSend;
    *status = channel_transfer(thread, send);
    if(*status == IpcWouldBlock) {
        ipc_handle_t* handle = handle_get(thread->parent, thread->ipc_handle);
        if(!handle)
            fatal("woken IPC operation lost its handle\n");
        channel_wait(thread, handle, send);
        return false;
    }
    return true;
}

static void channel_cancel_operations(process_t* process, uintptr_t value) {
    for(list_node_t* node = list_begin(process->threads); node; node = node->next) {
        thread_t* thread = (thread_t*)node->data;
        if(thread->ipc_operation && thread->ipc_handle == value) {
            ipc_thread_cancel(thread);
            thread->context->state.rax = IpcCancelled;
            sched_unblock(thread);
        }
    }
}

static void channel_release(ipc_channel_t* channel) {
    ipc_channel_t** link = &channels;
    while(*link != channel)
        link = &(*link)->next;
    *link = channel->next;
    kheap_free(channel);
}

ipc_status_t ipc_channel_close(process_t* process, uintptr_t value) {
    ipc_handle_t* handle = handle_get(process, value);
    if(!handle)
        return IpcInvalidEndpoint;
    ipc_channel_t* channel = handle->channel;
    channel->closed[handle->side] = true;
    if(!channel->joined)
        channel->closed[1] = true;
    handle->channel = NULL;
    channel_cancel_operations(process, value);
    sched_wake((uintptr_t)&channel->queues[0]);
    sched_wake((uintptr_t)&channel->queues[1]);
    if(channel->closed[0] && channel->closed[1])
        channel_release(channel);
    return IpcOk;
}

void ipc_channel_process_destroy(process_t* process) {
    for(size_t i = 0; i < process->ipc_handle_count; ++i) {
        ipc_handle_t* handle = &process->ipc_handles[i];
        if(handle->channel)
            ipc_channel_close(process, handle_value(process, handle));
    }
    if(process->ipc_handles) {
        kheap_free(process->ipc_handles);
        process->ipc_handles = NULL;
        process->ipc_handle_count = 0;
    }
}
