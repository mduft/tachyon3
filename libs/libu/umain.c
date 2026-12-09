/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "libu.h"

static uapi_desc_t const* udesc;

extern int main(void);

void umain(uapi_desc_t const* uapi) {
    udesc = uapi;
    (void)main();
}

uapi_desc_t const* udesc_get(void) {
    return udesc;
}

ipc_status_t ulog(char const* message) {
    return udesc->log(Info, message);
}

uapi_word_t uprocess_id(void) {
    return udesc->syscall(SysProcessId, 0, 0);
}

ipc_status_t uuptime(uapi_word_t* result) {
    return udesc->uptime(result);
}

ipc_status_t uprocess_start(char const* name, uapi_word_t* pid) {
    if(!name || !pid)
        return IpcInvalidMessage;
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = IpcProcessStart;
    message.value = 0;
    message.length = 0;
    while(message.length < IPC_NAME_MAX && name[message.length]) {
        message.data[message.length] = (unsigned char)name[message.length];
        ++message.length;
    }
    if(name[message.length])
        return IpcTooLarge;
    ipc_status_t status = udesc->syscall(SysIpcCall, IpcEndpointProcess, (uapi_word_t)&message);
    if(status == IpcOk)
        *pid = message.value;
    return status;
}

ipc_status_t uprocess_wait_others(void) {
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = IpcProcessWaitOthers;
    message.length = 0;
    message.value = 0;
    return udesc->syscall(SysIpcCall, IpcEndpointProcess, (uapi_word_t)&message);
}

static ipc_status_t uipc_open_call(syscall_t call, char const* name, uapi_word_t* handle) {
    ipc_open_t request;
    request.version = IPC_MESSAGE_VERSION;
    request.handle = 0;
    unsigned int i = 0;
    while(i < IPC_NAME_MAX && name[i]) {
        request.name[i] = name[i];
        ++i;
    }
    if(name[i])
        return IpcTooLarge;
    for(; i <= IPC_NAME_MAX; ++i)
        request.name[i] = 0;
    ipc_status_t status = udesc->syscall(call, (uapi_word_t)&request, 0);
    if(status == IpcOk)
        *handle = request.handle;
    return status;
}

ipc_status_t uipc_create(char const* name, uapi_word_t* handle) {
    return uipc_open_call(SysIpcCreate, name, handle);
}

ipc_status_t uipc_open(char const* name, uapi_word_t* handle) {
    return uipc_open_call(SysIpcOpen, name, handle);
}

ipc_status_t uipc_send(uapi_word_t handle, ipc_message_t const* message, uapi_word_t flags) {
    if(message->length > IPC_INLINE_MAX)
        return IpcTooLarge;
    ipc_io_t request;
    request.flags = flags;
    request.message.version = message->version;
    request.message.method = message->method;
    request.message.length = message->length;
    request.message.value = message->value;
    for(uapi_word_t i = 0; i < message->length; ++i)
        request.message.data[i] = message->data[i];
    return udesc->syscall(SysIpcSend, handle, (uapi_word_t)&request);
}

ipc_status_t uipc_recv(uapi_word_t handle, ipc_message_t* message, uapi_word_t flags) {
    ipc_io_t request;
    request.flags = flags;
    ipc_status_t status = udesc->syscall(SysIpcRecv, handle, (uapi_word_t)&request);
    if(status == IpcOk)
        *message = request.message;
    return status;
}

ipc_status_t uipc_close(uapi_word_t handle) {
    return udesc->syscall(SysIpcClose, handle, 0);
}
