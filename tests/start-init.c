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
    if(udesc_get()->syscall(SysIpcCall, IpcEndpointVfs, (uapi_word_t)&message) != IpcUnsupported)
        goto failed;
    message.method = IpcVfsList;
    message.length = 1;
    message.data[0] = 0;
    if(udesc_get()->syscall(SysIpcCall, IpcEndpointVfs, (uapi_word_t)&message) != IpcInvalidMessage)
        goto failed;
    char entry_name[IPC_NAME_MAX + 1] = { 'x', 0 };
    if(uvfs_list("/rd", 0, 0) != IpcInvalidMessage ||
       uvfs_list("/rd", (uapi_word_t)-1, entry_name) != IpcEndOfDirectory ||
       entry_name[0] != 'x' ||
       uvfs_list("/rd", 0, entry_name) != IpcOk || !entry_name[0] ||
       uvfs_list("/missing", 0, entry_name) != IpcNotFound ||
       uvfs_list("/rd/bad.tapp", 0, entry_name) != IpcUnsupported)
        goto failed;
    uapi_word_t file, other, count, position;
    char data[IPC_INLINE_MAX];
    if(uvfs_open("/rd/./bad.tapp", &file) != IpcOk ||
       uvfs_open("/rd/bad.tapp", &other) != IpcOk || file == other ||
       uvfs_read(file, data, 2, &count) != IpcOk || count != 2 ||
       data[0] != 'i' || data[1] != 'n' ||
       uvfs_read(file, data, 2, &count) != IpcOk || count != 2 ||
       data[0] != 'v' || data[1] != 'a' ||
       uvfs_read(other, data, 2, &count) != IpcOk || data[0] != 'i' ||
       uvfs_seek(file, 0, IpcVfsEnd, &position) != IpcOk || position != 14 ||
       uvfs_read(file, data, sizeof(data), &count) != IpcOk || count ||
       uvfs_seek(file, -2, IpcVfsEnd, &position) != IpcOk || position != 12 ||
       uvfs_seek(file, -15, IpcVfsCurrent, &position) != IpcInvalidMessage ||
       uvfs_read(file, data, 2, &count) != IpcOk || count != 2 ||
       data[0] != 'l' || data[1] != 'e' ||
       uvfs_read(file, data, IPC_INLINE_MAX + 1, &count) != IpcTooLarge ||
       uvfs_close(file) != IpcOk || uvfs_close(file) != IpcInvalidEndpoint ||
       uvfs_close(other) != IpcOk)
        goto failed;
    uapi_word_t vfs_grant = IpcEndpointVfs, vfs_child;
    if(uvfs_open("/rd/bad.tapp", &file) != IpcOk ||
       uipc_create("test.vfs", &channel) != IpcOk ||
       uprocess_start_with_services("start-child.tapp", &vfs_grant, 1, &vfs_child) != IpcOk)
        goto failed;
    message.version = IPC_MESSAGE_VERSION;
    message.method = 1;
    message.length = 0;
    message.value = file;
    if(uipc_send(channel, &message, 0) != IpcOk ||
       uipc_recv(channel, &message, 0) != IpcOk || message.value != 1 ||
       uprocess_wait(vfs_child) != IpcOk || uipc_close(channel) != IpcOk ||
       uvfs_read(file, data, 2, &count) != IpcOk || data[0] != 'i' ||
       uvfs_close(file) != IpcOk)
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
