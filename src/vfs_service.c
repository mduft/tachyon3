/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "vfs.h"
#include "ipc.h"
#include "process.h"
#include "thread.h"
#include "extp.h"
#include "kheap.h"
#include "mem.h"
#include "string.h"

#define VFS_HANDLE_LIMIT 64u

typedef struct vfs_user_handle {
    struct vfs_user_handle* next;
    process_t* owner;
    uapi_word_t id;
    vfs_handle_t* file;
} vfs_user_handle_t;

static vfs_user_handle_t* handles;
static uapi_word_t next_handle = 1;

void vfs_process_destroy(process_t* process) {
    vfs_user_handle_t** link = &handles;
    while(*link) {
        vfs_user_handle_t* handle = *link;
        if(handle->owner != process) {
            link = &handle->next;
            continue;
        }
        *link = handle->next;
        vfs_close(handle->file);
        kheap_free(handle);
    }
}

static ipc_status_t vfs_error(ssize_t result) {
    switch(result) {
    case ERR_EOF: return IpcEndOfDirectory;
    case ERR_NOTFOUND: return IpcNotFound;
    case ERR_NOMEM: return IpcNoResources;
    case ERR_NOTDIR:
    case ERR_ISDIR:
    case ERR_READONLY: return IpcUnsupported;
    default: return IpcInvalidMessage;
    }
}

static ipc_status_t path_request(ipc_message_t* message, path_t** path) {
    if(!message->length || message->length > IPC_VFS_PATH_MAX + 1 ||
       message->data[0] != '/' || message->data[message->length - 1])
        return IpcInvalidMessage;
    for(size_t i = 0; i + 1 < message->length; ++i)
        if(!message->data[i])
            return IpcInvalidMessage;
    *path = path_create((char const*)message->data, &kheap);
    return *path ? IpcOk : IpcNoResources;
}

static ipc_status_t vfs_path_service(ipc_message_t* message) {
    path_t* path;
    ipc_status_t status = path_request(message, &path);
    if(status != IpcOk)
        return status;
    vfs_handle_t* file;
    ssize_t opened = vfs_open_result(path, &file);
    path_destroy(path);
    if(opened < 0)
        return vfs_error(opened);
    if(message->method == IpcVfsList) {
        fs_dirent_t entry;
        ssize_t result = vfs_list_entry(file, message->value, &entry);
        vfs_close(file);
        if(result < 0)
            return vfs_error(result);
        message->length = strlen(entry.name) + 1;
        memcpy(message->data, entry.name, message->length);
        return IpcOk;
    }
    process_t* owner = thr_current()->parent;
    size_t count = 0;
    for(vfs_user_handle_t* handle = handles; handle; handle = handle->next)
        if(handle->owner == owner)
            ++count;
    if(count >= VFS_HANDLE_LIMIT || !next_handle) {
        vfs_close(file);
        return IpcNoResources;
    }
    vfs_user_handle_t* handle = kheap_alloc(sizeof(*handle));
    if(!handle) {
        vfs_close(file);
        return IpcNoResources;
    }
    *handle = (vfs_user_handle_t){ .next = handles, .owner = owner,
                                 .id = next_handle++, .file = file };
    handles = handle;
    message->value = handle->id;
    message->length = 0;
    return IpcOk;
}

static ipc_status_t vfs_service(ipc_message_t* message) {
    if(message->method == IpcVfsList || message->method == IpcVfsOpen)
        return vfs_path_service(message);
    if(message->method != IpcVfsRead && message->method != IpcVfsSeek &&
       message->method != IpcVfsClose)
        return IpcUnsupported;
    vfs_user_handle_t** link = &handles;
    while(*link && ((*link)->owner != thr_current()->parent || (*link)->id != message->value))
        link = &(*link)->next;
    if(!*link)
        return IpcInvalidEndpoint;
    vfs_user_handle_t* handle = *link;
    if(message->method == IpcVfsClose) {
        if(message->length)
            return IpcInvalidMessage;
        *link = handle->next;
        vfs_close(handle->file);
        kheap_free(handle);
        return IpcOk;
    }
    if(message->method == IpcVfsRead) {
        uapi_word_t count;
        if(message->length != sizeof(count))
            return IpcInvalidMessage;
        memcpy(&count, message->data, sizeof(count));
        if(count > IPC_INLINE_MAX)
            return IpcTooLarge;
        ssize_t result = vfs_read(handle->file, message->data, count);
        if(result < 0)
            return vfs_error(result);
        message->length = result;
        return IpcOk;
    }
    ipc_vfs_seek_t request;
    if(message->length != sizeof(request))
        return IpcInvalidMessage;
    memcpy(&request, message->data, sizeof(request));
    if(request.whence > IpcVfsEnd)
        return IpcInvalidMessage;
    off_t position = vfs_seek(handle->file, request.offset, (fs_whence_t)request.whence);
    if(position < 0)
        return vfs_error(position);
    message->value = position;
    message->length = 0;
    return IpcOk;
}

static ipc_service_desc_t const vfs_service_desc = {
    .endpoint = IpcEndpointVfs, .handler = vfs_service, .reply_payload = true,
};

static ipc_service_desc_t const* vfs_service_extp(void) {
    return &vfs_service_desc;
}

INSTALL_EXTENSION(EXTP_IPC_SERVICE, vfs_service_extp, "vfs")
