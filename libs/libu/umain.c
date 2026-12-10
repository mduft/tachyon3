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

static ipc_status_t uipc_copy_name(char* target, char const* name, uapi_word_t* length) {
    uapi_word_t i = 0;
    while(i < IPC_NAME_MAX && name[i]) {
        target[i] = name[i];
        ++i;
    }
    if(name[i])
        return IpcTooLarge;
    *length = i;
    return IpcOk;
}

static ipc_status_t uprocess_start_call(ipc_message_t* message, uapi_word_t* pid) {
    message->version = IPC_MESSAGE_VERSION;
    message->value = 0;
    ipc_status_t status = udesc->syscall(SysIpcCall, IpcEndpointProcess, (uapi_word_t)message);
    if(status == IpcOk)
        *pid = message->value;
    return status;
}

ipc_status_t uprocess_start(char const* name, uapi_word_t* pid) {
    if(!name || !pid)
        return IpcInvalidMessage;
    ipc_message_t message;
    message.method = IpcProcessStart;
    ipc_status_t status = uipc_copy_name((char*)message.data, name, &message.length);
    if(status != IpcOk)
        return status;
    return uprocess_start_call(&message, pid);
}

ipc_status_t uprocess_start_with_services(char const* name, uapi_word_t const* services,
                                          uapi_word_t count, uapi_word_t* pid) {
    if(!name || !pid || (count && !services))
        return IpcInvalidMessage;
    if(count > (IPC_INLINE_MAX - sizeof(ipc_process_start_services_t)) / sizeof(uapi_word_t))
        return IpcTooLarge;
    ipc_message_t message;
    message.method = IpcProcessStartWithServices;
    message.length = sizeof(ipc_process_start_services_t) + count * sizeof(uapi_word_t);
    uapi_word_t length;
    ipc_status_t status = uipc_copy_name((char*)message.data, name, &length);
    if(status != IpcOk)
        return status;
    for(uapi_word_t i = length; i <= IPC_NAME_MAX; ++i)
        message.data[i] = 0;
    for(uapi_word_t i = 0; i < count; ++i)
        for(unsigned int j = 0; j < sizeof(uapi_word_t); ++j)
            message.data[sizeof(ipc_process_start_services_t) + i * sizeof(uapi_word_t) + j] =
                (unsigned char)(services[i] >> (j * 8));
    return uprocess_start_call(&message, pid);
}

ipc_status_t uprocess_wait_others(void) {
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = IpcProcessWaitOthers;
    message.length = 0;
    message.value = 0;
    return udesc->syscall(SysIpcCall, IpcEndpointProcess, (uapi_word_t)&message);
}

ipc_status_t uprocess_wait(uapi_word_t pid) {
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = IpcProcessWait;
    message.length = 0;
    message.value = pid;
    return udesc->syscall(SysIpcCall, IpcEndpointProcess, (uapi_word_t)&message);
}

ipc_status_t uconsole_read(char* character) {
    if(!character)
        return IpcInvalidMessage;
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = IpcConsoleRead;
    message.length = 0;
    message.value = 0;
    ipc_status_t status = udesc->syscall(SysIpcCall, IpcEndpointConsole, (uapi_word_t)&message);
    if(status == IpcOk)
        *character = (char)message.value;
    return status;
}

ipc_status_t uconsole_write(char const* text) {
    if(!text)
        return IpcInvalidMessage;
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = IpcConsoleWrite;
    message.value = 0;
    message.length = 0;
    while(message.length < IPC_INLINE_MAX && text[message.length]) {
        message.data[message.length] = text[message.length];
        ++message.length;
    }
    if(text[message.length])
        return IpcTooLarge;
    return udesc->syscall(SysIpcCall, IpcEndpointConsole, (uapi_word_t)&message);
}

ipc_status_t upower_request(int reboot) {
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = reboot ? IpcPowerReboot : IpcPowerOff;
    message.length = 0;
    message.value = 0;
    return udesc->syscall(SysIpcCall, IpcEndpointPower, (uapi_word_t)&message);
}

static ipc_status_t uipc_open_call(syscall_t call, char const* name, uapi_word_t* handle) {
    ipc_open_t request;
    request.version = IPC_MESSAGE_VERSION;
    request.handle = 0;
    uapi_word_t length;
    ipc_status_t status = uipc_copy_name(request.name, name, &length);
    if(status != IpcOk)
        return status;
    for(uapi_word_t i = length; i <= IPC_NAME_MAX; ++i)
        request.name[i] = 0;
    status = udesc->syscall(call, (uapi_word_t)&request, 0);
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
