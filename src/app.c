/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "app.h"
#include "image.h"
#include "rd_image.h"
#include "process.h"
#include "spc.h"
#include "pmem.h"
#include "vmem.h"
#include "vmem_mgmt.h"
#include "paging.h"
#include "mem.h"
#include "log.h"
#include "sched.h"
#include "ipc.h"
#include "extp.h"

static bool app_load(spc_t space, app_image_t const* image) {
    elf_header_t const* elf = image->elf;
    for(size_t i = 0; i < elf->phnum; ++i) {
        elf_program_t const* p = (elf_program_t const*)(image->data + elf->phoff + i * sizeof(*p));
        if(p->type != 1)
            continue;
        uintptr_t end = p->vaddr + p->memsz;
        for(uintptr_t v = ALIGN_DN(p->vaddr, PAGE_SIZE_4K); v < end; v += PAGE_SIZE_4K) {
            phys_addr_t phys = pmem_alloc(PAGE_SIZE_4K, PAGE_SIZE_4K);
            if(!phys) {
                error("cannot allocate application page\n");
                return false;
            }
            void* page = vmem_mgmt_map(phys);
            memset(page, 0, PAGE_SIZE_4K);
            uintptr_t first = max(v, p->vaddr);
            uintptr_t last = min(v + PAGE_SIZE_4K, p->vaddr + p->filesz);
            if(last > first)
                memcpy((uint8_t*)page + first - v,
                       image->data + p->offset + first - p->vaddr, last - first);
            vmem_mgmt_unmap(page);
            if(!vmem_map(space, phys, (void*)v, PG_USER | ((p->flags & 2) ? PG_WRITABLE : 0))) {
                pmem_free(phys, PAGE_SIZE_4K);
                error("cannot map application page\n");
                return false;
            }
        }
    }
    return true;
}

static ipc_status_t app_launch(char const* bundle_name, bool init, thread_t** result) {
    void const* bundle;
    size_t size;
    app_image_t image;
    if(!rd_find(bundle_name, &bundle, &size))
        return IpcNotFound;
    if(!app_image_validate(bundle, size, &image))
        return IpcInvalidMessage;

    spc_t space = spc_new();
    if(!space)
        return IpcNoResources;
    process_t* process = prc_new(space, PrioNormal);
    if(!process) {
        spc_delete(space);
        return IpcNoResources;
    }
    if(init && !ipc_grant(process, IpcEndpointProcess)) {
        prc_destroy(process);
        fatal("cannot grant init process service\n");
    }
    if(!app_load(space, &image)) {
        prc_destroy(process);
        return IpcNoResources;
    }
    thread_t* thread = thr_create(process, (thread_start_t)(uintptr_t)image.elf->entry, IsolationUser);
    if(!thread) {
        error("cannot create application thread\n");
        prc_destroy(process);
        return IpcNoResources;
    }
    *result = thread;
    sched_add(thread);
    return IpcOk;
}

static thread_t* app_start_internal(char const* bundle_name, bool init) {
    thread_t* thread = NULL;
    ipc_status_t status = app_launch(bundle_name, init, &thread);
    if(status != IpcOk)
        error("cannot start application bundle '%s' (status %d)\n", bundle_name, status);
    return thread;
}

thread_t* app_start(char const* bundle_name) {
    return app_start_internal(bundle_name, false);
}

thread_t* app_start_init(char const* bundle_name) {
    return app_start_internal(bundle_name, true);
}

static ipc_status_t app_ipc_service(ipc_message_t* message) {
    if(message->method == IpcProcessWaitOthers) {
        if(message->length)
            return IpcInvalidMessage;
        return prc_wait_others() ? IpcWouldBlock : IpcOk;
    }
    if(message->method != IpcProcessStart)
        return IpcUnsupported;
    if(!message->length || message->length > IPC_NAME_MAX)
        return IpcInvalidMessage;
    char name[IPC_NAME_MAX + 1];
    for(size_t i = 0; i < message->length; ++i) {
        if(!message->data[i])
            return IpcInvalidMessage;
        name[i] = message->data[i];
    }
    name[message->length] = 0;
    thread_t* thread;
    ipc_status_t status = app_launch(name, false, &thread);
    if(status == IpcOk)
        message->value = thread->parent->id;
    return status;
}

static ipc_service_desc_t const app_ipc_desc = {
    .endpoint = IpcEndpointProcess,
    .handler = app_ipc_service,
    .bootstrap = false,
};

static ipc_service_desc_t const* app_ipc_extp(void) {
    return &app_ipc_desc;
}

INSTALL_EXTENSION(EXTP_IPC_SERVICE, app_ipc_extp, "process")
