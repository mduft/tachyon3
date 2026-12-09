/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "libu.h"

int main(void) {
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
