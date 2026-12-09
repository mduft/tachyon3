/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "libu.h"

#define EXCHANGES 64u

int main(void) {
    uapi_word_t handle;
    ipc_status_t status = uipc_create("demo.exchange", &handle);
    int creator = status == IpcOk;
    if(status == IpcAlreadyExists)
        status = uipc_open("demo.exchange", &handle);
    if(status != IpcOk)
        goto failed;
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.length = 1;
    for(unsigned int i = 0; i < EXCHANGES; ++i) {
        if(creator) {
            message.method = 1;
            message.value = i;
            message.data[0] = (unsigned char)(i ^ 0x5a);
            if(uipc_send(handle, &message, 0) != IpcOk ||
               uipc_recv(handle, &message, 0) != IpcOk ||
               message.method != 2 || message.value != i ||
               message.length != 1 || message.data[0] != (unsigned char)(i ^ 0x5a))
                goto failed;
        } else {
            if(uipc_recv(handle, &message, 0) != IpcOk ||
               message.method != 1 || message.value != i ||
               message.length != 1 || message.data[0] != (unsigned char)(i ^ 0x5a))
                goto failed;
            message.method = 2;
            if(uipc_send(handle, &message, 0) != IpcOk)
                goto failed;
        }
    }
    if(uipc_close(handle) != IpcOk ||
       ulog(creator ? "ipc creator exchanged 64 messages\n" : "ipc peer exchanged 64 messages\n") != IpcOk)
        goto failed;
    return 0;
failed:
    ulog("error: IPC application exchange failed\n");
    return 1;
}
