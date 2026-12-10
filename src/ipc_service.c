/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */

#include "ipc_internal.h"
#include "process.h"
#include "thread.h"
#include "mem.h"
#include "log.h"
#include "extp.h"
#include "kheap.h"
#include "intr.h"

static ipc_service_desc_t const** services;
static size_t service_count;

bool ipc_grant(process_t* process, unsigned int endpoint) {
    INTR_KERNEL_GUARD;
    if(!process || endpoint >= service_count || !services[endpoint])
        return false;
    if(endpoint >= process->ipc_endpoint_count) {
        size_t count = (size_t)endpoint + 1;
        uint8_t* endpoints = kheap_realloc(process->ipc_endpoints, count);
        if(!endpoints)
            return false;
        memset(endpoints + process->ipc_endpoint_count, 0, count - process->ipc_endpoint_count);
        process->ipc_endpoints = endpoints;
        process->ipc_endpoint_count = count;
    }
    process->ipc_endpoints[endpoint] = 1;
    return true;
}

bool ipc_has_access(process_t const* process, uintptr_t endpoint) {
    INTR_KERNEL_GUARD;
    return process && endpoint < process->ipc_endpoint_count && process->ipc_endpoints[endpoint];
}

static ipc_status_t service_read_message(uintptr_t address, ipc_message_t* message) {
    size_t header_size = IPC_MESSAGE_HEADER_SIZE;
    if(!ipc_user_range(address, header_size, true))
        return ipc_bad_pointer();
    memcpy(message, (void const*)address, header_size);
    ipc_status_t status = ipc_message_validate(message);
    if(status != IpcOk)
        return status;
    if(message->length) {
        if(address > (uintptr_t)-1 - header_size ||
           !ipc_user_range(address + header_size, message->length, false))
            return ipc_bad_pointer();
        memcpy(message->data, (void const*)(address + header_size), message->length);
    }
    return IpcOk;
}

static bool service_waiting(thread_t const* thread, ipc_status_t status) {
    if(thread->state != Waiting)
        return false;
    if(status != IpcWouldBlock)
        fatal("blocked IPC service returned unexpected status\n");
    return true;
}

static ipc_status_t service_write_message(uintptr_t address, ipc_message_t const* message,
                                          bool payload) {
    if(message->length > IPC_INLINE_MAX)
        return IpcTooLarge;
    size_t size = IPC_MESSAGE_HEADER_SIZE + (payload ? message->length : 0);
    if(!ipc_user_range(address, size, true))
        return ipc_bad_pointer();
    memcpy((void*)address, message, size);
    return IpcOk;
}

uintptr_t ipc_service_call(syscall_t call, uintptr_t endpoint, uintptr_t address) {
    (void)call;
    process_t* process = thr_current()->parent;
    if(endpoint >= service_count || !services[endpoint] || !ipc_has_access(process, endpoint))
        return IpcInvalidEndpoint;

    ipc_message_t message;
    ipc_status_t status = service_read_message(address, &message);
    if(status != IpcOk)
        return status;
    status = services[endpoint]->handler(&message);
    thread_t* thread = thr_current();
    if(service_waiting(thread, status)) {
        thread->ipc_operation = SysIpcCall;
        thread->ipc_handle = endpoint;
        thread->ipc_buffer = address;
        memcpy(&thread->ipc_message, &message, IPC_MESSAGE_HEADER_SIZE + message.length);
        return status;
    }
    if(status == IpcOk)
        status = service_write_message(address, &message, services[endpoint]->reply_payload);
    return status;
}

bool ipc_service_resume(thread_t* thread, ipc_status_t* status) {
    size_t header_size = IPC_MESSAGE_HEADER_SIZE;
    if(!ipc_user_range(thread->ipc_buffer, header_size, true)) {
        *status = IpcInvalidMessage;
    } else {
        *status = services[thread->ipc_handle]->handler(&thread->ipc_message);
        if(service_waiting(thread, *status))
            return false;
        if(*status == IpcOk)
            *status = service_write_message(thread->ipc_buffer, &thread->ipc_message,
                                             services[thread->ipc_handle]->reply_payload);
    }
    return true;
}

void ipc_service_process_destroy(process_t* process) {
    if(process->ipc_endpoints) {
        kheap_free(process->ipc_endpoints);
        process->ipc_endpoints = NULL;
        process->ipc_endpoint_count = 0;
    }
}

static void service_table_grow(size_t count, char const* descr) {
    if(count > (size_t)-1 / sizeof(*services))
        fatal("IPC service table too large: %s\n", descr);
    ipc_service_desc_t const** grown = kheap_realloc(services, count * sizeof(*services));
    if(!grown)
        fatal("cannot register IPC service: %s\n", descr);
    memset(grown + service_count, 0, (count - service_count) * sizeof(*services));
    services = grown;
    service_count = count;
}

static void ipc_service_register(char const* tag, extp_func_t func, char const* descr) {
    (void)tag;
    ipc_service_desc_t const* desc = ((ipc_service_extp)func)();
    if(!desc || !desc->handler || !desc->endpoint)
        fatal("invalid IPC service: %s\n", descr);
    if(desc->endpoint >= service_count)
        service_table_grow((size_t)desc->endpoint + 1, descr);
    if(services[desc->endpoint])
        fatal("duplicate IPC endpoint %d: %s\n", desc->endpoint, descr);
    services[desc->endpoint] = desc;
    trace("IPC service %d: %s\n", desc->endpoint, descr);
}

void ipc_service_init(void) {
    extp_iterate(EXTP_IPC_SERVICE, ipc_service_register);
}
