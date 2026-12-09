/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "libu.h"

int main(void) {
    uapi_word_t pid = 123, first, second;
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
    if(uprocess_start(0, &pid) != IpcInvalidMessage ||
       uprocess_start("", &pid) != IpcInvalidMessage ||
       uprocess_start(long_name, &pid) != IpcTooLarge ||
       uprocess_start("missing.tapp", &pid) != IpcNotFound || pid != 123 ||
       uprocess_start("bad.tapp", &pid) != IpcInvalidMessage || pid != 123 ||
       uprocess_wait_others() != IpcOk ||
       uprocess_start("start-child.tapp", &first) != IpcOk ||
       uprocess_start("start-child.tapp", &second) != IpcOk ||
       first == second || first == uprocess_id() || second == uprocess_id())
        goto failed;
    ulog("start test: init waiting\n");
    if(uprocess_wait_others() != IpcOk)
        goto failed;
    ulog("start test: init finished waiting\n");
    return 0;
failed:
    ulog("error: process service test failed\n");
    return 1;
}
