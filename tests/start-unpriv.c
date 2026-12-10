/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "libu.h"

int main(void) {
    uapi_word_t handle, pid = 123, uptime;
    char name[IPC_NAME_MAX + 1];
    if(uipc_open("test.unprivileged", &handle) != IpcOk)
        return 1;
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = 1;
    message.length = 0;
    message.value = ulog("unexpected log grant\n") == IpcInvalidEndpoint &&
                    uuptime(&uptime) == IpcInvalidEndpoint &&
                    uprocess_start("start-child.tapp", &pid) == IpcInvalidEndpoint &&
                    uprocess_wait(pid) == IpcInvalidEndpoint &&
                    uconsole_read((char*)&uptime) == IpcInvalidEndpoint &&
                    upower_request(0) == IpcInvalidEndpoint &&
                    uvfs_list("/rd", 0, name) == IpcInvalidEndpoint &&
                    uvfs_open("/rd/bad.tapp", &uptime) == IpcInvalidEndpoint &&
                    pid == 123;
    if(uipc_send(handle, &message, 0) != IpcOk || uipc_close(handle) != IpcOk)
        return 1;
    return 0;
}
