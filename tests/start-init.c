/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "libu.h"

int main(void) {
    uapi_word_t pid = 123, first, second, channel;
    uapi_word_t grants[] = { IpcEndpointLog, IpcEndpointTime };
    uapi_word_t unavailable = 999;
    char long_name[IPC_NAME_MAX + 2];
    for(unsigned int i = 0; i < IPC_NAME_MAX + 1; ++i)
        long_name[i] = 'x';
    long_name[IPC_NAME_MAX + 1] = 0;
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.value = 0;
    message.method = IpcProcessStart;
    message.length = 0;
    if(udesc_get()->syscall(SysIpcCall, IpcEndpointProcess, (uapi_word_t)&message) != IpcInvalidMessage)
        goto failed;
    message.length = 2;
    message.data[0] = 'x';
    message.data[1] = 0;
    if(udesc_get()->syscall(SysIpcCall, IpcEndpointProcess, (uapi_word_t)&message) != IpcInvalidMessage)
        goto failed;
    message.length = IPC_INLINE_MAX + 1;
    if(udesc_get()->syscall(SysIpcCall, IpcEndpointProcess, (uapi_word_t)&message) != IpcTooLarge)
        goto failed;
    message.length = 0;
    message.method = 99;
    if(udesc_get()->syscall(SysIpcCall, IpcEndpointProcess, (uapi_word_t)&message) != IpcUnsupported)
        goto failed;
    uapi_word_t handles[40];
    char name[] = "test.limit.00";
    for(unsigned int i = 0; i < 40; ++i) {
        name[11] = '0' + i / 10;
        name[12] = '0' + i % 10;
        if(uipc_create(name, &handles[i]) != IpcOk)
            goto failed;
    }
    for(unsigned int i = 0; i < 40; ++i)
        if(uipc_close(handles[i]) != IpcOk)
            goto failed;
    name[11] = '0';
    name[12] = '0';
    if(uipc_create(name, &channel) != IpcOk || channel == handles[0] ||
       uipc_close(handles[0]) != IpcInvalidEndpoint || uipc_close(channel) != IpcOk)
        goto failed;
    if(uprocess_start(0, &pid) != IpcInvalidMessage ||
       uprocess_start("", &pid) != IpcInvalidMessage ||
       uprocess_start(long_name, &pid) != IpcTooLarge ||
       uprocess_start("missing.tapp", &pid) != IpcNotFound || pid != 123 ||
       uprocess_start("bad.tapp", &pid) != IpcInvalidMessage || pid != 123 ||
       uprocess_start_with_services("start-child.tapp", &unavailable, 1, &pid) != IpcInvalidEndpoint ||
       pid != 123 ||
       uprocess_wait_others() != IpcOk)
        goto failed;
    ipc_message_t result;
    if(uipc_create("test.unprivileged", &channel) != IpcOk ||
       uprocess_start("start-unpriv.tapp", &pid) != IpcOk ||
       uipc_recv(channel, &result, 0) != IpcOk || result.value != 1 ||
       uipc_close(channel) != IpcOk || uprocess_wait(pid) != IpcOk ||
       uprocess_wait(pid) != IpcNotFound ||
       uprocess_start_with_services("start-child.tapp", grants, 2, &first) != IpcOk ||
       uprocess_start_with_services("start-child.tapp", grants, 2, &second) != IpcOk ||
       first == second || first == uprocess_id() || second == uprocess_id())
        goto failed;
    ulog("start test: init waiting\n");
    if(uprocess_wait(first) != IpcOk || uprocess_wait_others() != IpcOk)
        goto failed;
    if(uprocess_wait(first) != IpcNotFound ||
       uprocess_wait(second) != IpcOk || uprocess_wait(uprocess_id()) != IpcNotFound)
        goto failed;
    ulog("start test: init finished waiting\n");
    return 0;
failed:
    ulog("error: process service test failed\n");
    return 1;
}
