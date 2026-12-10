/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "app.h"
#include "image.h"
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
#include "kheap.h"
#include "vfs.h"
#include "string.h"

typedef struct app_child {
    struct app_child* next;
    pid_t parent;
    pid_t child;
    bool finished;
} app_child_t;

static app_child_t* children;

void app_process_destroy(process_t* process) {
    app_child_t** link = &children;
    while(*link) {
        app_child_t* child = *link;
        if(child->parent == process->id) {
            *link = child->next;
            kheap_free(child);
        } else {
            if(child->child == process->id)
                child->finished = true;
            link = &child->next;
        }
    }
    sched_wake((uintptr_t)&children);
}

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

static uapi_word_t app_grant_at(void const* grants, size_t index) {
    uapi_word_t endpoint;
    memcpy(&endpoint, (uint8_t const*)grants + index * sizeof(endpoint), sizeof(endpoint));
    return endpoint;
}

static bool app_grant_services(process_t* process, void const* grants, size_t count) {
    for(size_t i = 0; i < count; ++i)
        if(!ipc_grant(process, (unsigned int)app_grant_at(grants, i)))
            return false;
    return true;
}

static ipc_status_t app_launch_image(app_image_t const* image, void const* grants,
                               size_t grant_count, process_t* parent, thread_t** result) {
    spc_t space = spc_new();
    if(!space)
        return IpcNoResources;
    process_t* process = prc_new(space, PrioNormal);
    if(!process) {
        spc_delete(space);
        return IpcNoResources;
    }
    if(!app_grant_services(process, grants, grant_count)) {
        prc_destroy(process);
        return IpcNoResources;
    }
    if(!app_load(space, image)) {
        prc_destroy(process);
        return IpcNoResources;
    }
    thread_t* thread = thr_create(process, (thread_start_t)(uintptr_t)image->elf->entry, IsolationUser);
    if(!thread) {
        error("cannot create application thread\n");
        prc_destroy(process);
        return IpcNoResources;
    }
    if(parent) {
        app_child_t* child = kheap_alloc(sizeof(*child));
        if(!child) {
            thr_delete(thread);
            prc_destroy(process);
            return IpcNoResources;
        }
        child->parent = parent->id;
        child->child = process->id;
        child->finished = false;
        child->next = children;
        children = child;
    }
    *result = thread;
    sched_add(thread);
    return IpcOk;
}

static ipc_status_t app_launch(char const* bundle_name, void const* grants,
                               size_t grant_count, process_t* parent, thread_t** result) {
    char absolute[IPC_NAME_MAX + 5];
    size_t length = strlen(bundle_name);
    if(length > IPC_NAME_MAX)
        return IpcTooLarge;
    if(bundle_name[0] == '/')
        memcpy(absolute, bundle_name, length + 1);
    else {
        memcpy(absolute, "/rd/", 4);
        memcpy(absolute + 4, bundle_name, length + 1);
    }
    path_t* path = path_create(absolute, &kheap);
    if(!path)
        return IpcNoResources;
    vfs_handle_t* file;
    ssize_t opened = vfs_open_result(path, &file);
    path_destroy(path);
    if(opened < 0)
        return opened == ERR_NOMEM ? IpcNoResources : IpcNotFound;
    off_t size = vfs_seek(file, 0, End);
    /* Bound loader allocations independently of the mounted filesystem. */
    if(size < 0 || size > APP_IMAGE_END - APP_IMAGE_START) {
        vfs_close(file);
        return IpcInvalidMessage;
    }
    void* bundle = kheap_alloc(size ? size : 1);
    if(!bundle) {
        vfs_close(file);
        return IpcNoResources;
    }
    ipc_status_t status = IpcInvalidMessage;
    app_image_t image;
    size_t received = 0;
    if(vfs_seek(file, 0, Start) == 0) {
        while(received < (size_t)size) {
            ssize_t count = vfs_read(file, (uint8_t*)bundle + received, size - received);
            if(count <= 0 || (size_t)count > (size_t)size - received)
                break;
            received += count;
        }
    }
    if(received == (size_t)size && app_image_validate(bundle, size, &image))
        status = app_launch_image(&image, grants, grant_count, parent, result);
    vfs_close(file);
    kheap_free(bundle);
    return status;
}

static thread_t* app_start_internal(char const* bundle_name, bool init) {
    thread_t* thread = NULL;
    uapi_word_t grants[] = { IpcEndpointLog, IpcEndpointTime, IpcEndpointProcess,
                             IpcEndpointConsole, IpcEndpointPower, IpcEndpointVfs };
    ipc_status_t status = app_launch(bundle_name, grants, init ? 6 : 2, NULL, &thread);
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

typedef struct {
    char name[IPC_NAME_MAX + 1];
    void const* grants;
    size_t grant_count;
} app_start_request_t;

static ipc_status_t app_read_start_name(ipc_message_t const* message, char* name) {
    if(!message->length || message->length > IPC_NAME_MAX)
        return IpcInvalidMessage;
    for(size_t i = 0; i < message->length; ++i) {
        if(!message->data[i])
            return IpcInvalidMessage;
        name[i] = message->data[i];
    }
    name[message->length] = 0;
    return IpcOk;
}

static ipc_status_t app_read_start_with_services(ipc_message_t const* message,
                                                  app_start_request_t* request) {
    size_t name_size = sizeof(ipc_process_start_services_t);
    if(message->length < name_size || (message->length - name_size) % sizeof(uapi_word_t))
        return IpcInvalidMessage;
    memcpy(request->name, message->data, name_size);
    size_t i = 0;
    while(i < name_size && request->name[i])
        ++i;
    if(!i || i == name_size)
        return IpcInvalidMessage;
    request->grants = message->data + name_size;
    request->grant_count = (message->length - name_size) / sizeof(uapi_word_t);
    /* Validate every delegation before creating or scheduling the process. */
    for(i = 0; i < request->grant_count; ++i)
        if(!ipc_has_access(thr_current()->parent, app_grant_at(request->grants, i)))
            return IpcInvalidEndpoint;
    return IpcOk;
}

static ipc_status_t app_ipc_start(ipc_message_t* message) {
    app_start_request_t request = { .grants = NULL, .grant_count = 0 };
    ipc_status_t status = message->method == IpcProcessStart ?
        app_read_start_name(message, request.name) : app_read_start_with_services(message, &request);
    if(status != IpcOk)
        return status;
    thread_t* thread;
    status = app_launch(request.name, request.grants, request.grant_count,
                        thr_current()->parent, &thread);
    if(status == IpcOk)
        message->value = thread->parent->id;
    return status;
}

static ipc_status_t app_ipc_service(ipc_message_t* message) {
    switch(message->method) {
    case IpcProcessStart:
    case IpcProcessStartWithServices:
        return app_ipc_start(message);
    case IpcProcessWaitOthers:
        if(message->length)
            return IpcInvalidMessage;
        return prc_wait_others() ? IpcWouldBlock : IpcOk;
    case IpcProcessWait: {
        if(message->length)
            return IpcInvalidMessage;
        app_child_t** link = &children;
        while(*link && ((*link)->parent != thr_current()->parent->id ||
                         (*link)->child != message->value))
            link = &(*link)->next;
        if(!*link)
            return IpcNotFound;
        if(!(*link)->finished) {
            sched_wait(thr_current(), (uintptr_t)&children);
            return IpcWouldBlock;
        }
        app_child_t* child = *link;
        *link = child->next;
        kheap_free(child);
        return IpcOk;
    }
    default:
        return IpcUnsupported;
    }
}

static ipc_service_desc_t const app_ipc_desc = {
    .endpoint = IpcEndpointProcess,
    .handler = app_ipc_service,
};

static ipc_service_desc_t const* app_ipc_extp(void) {
    return &app_ipc_desc;
}

INSTALL_EXTENSION(EXTP_IPC_SERVICE, app_ipc_extp, "process")
