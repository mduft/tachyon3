/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "libu.h"

int main(void) {
    uapi_word_t channel;
    ipc_status_t rendezvous = uipc_open("test.vfs", &channel);
    if(rendezvous == IpcOk) {
        ipc_message_t request;
        if(uipc_recv(channel, &request, 0) != IpcOk)
            return 1;
        uapi_word_t handles[64], count;
        char buffer[2];
        int valid = uvfs_close(request.value) == IpcInvalidEndpoint;
        for(unsigned int i = 0; i < 64; ++i)
            if(uvfs_open("/rd/bad.tapp", &handles[i]) != IpcOk)
                valid = 0;
        uapi_word_t extra;
        if(valid && (uvfs_open("/rd/bad.tapp", &extra) != IpcNoResources ||
                     uvfs_read(handles[0], buffer, 2, &count) != IpcOk ||
                     count != 2 || buffer[0] != 'i' || buffer[1] != 'n'))
            valid = 0;
        request.value = valid;
        request.length = 0;
        if(uipc_send(channel, &request, 0) != IpcOk || uipc_close(channel) != IpcOk)
            return 1;
        /* Leave the file handles open to exercise process teardown. */
        return 0;
    }
    if(rendezvous != IpcNotFound)
        return 1;
    uapi_word_t pid = 42;
    if(uprocess_start("start-child.tapp", &pid) != IpcInvalidEndpoint || pid != 42 ||
       uprocess_wait_others() != IpcInvalidEndpoint) {
        ulog("error: process service unexpectedly granted to child\n");
        return 1;
    }
    uapi_word_t start, now;
    if(uuptime(&start) != IpcOk)
        return 1;
    do {
        udesc_get()->syscall(SysYield, 0, 0);
        if(uuptime(&now) != IpcOk)
            return 1;
    } while(now - start < 250000);
    ulog("start test: child denied process service\n");
    return 0;
}
