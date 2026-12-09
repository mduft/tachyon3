/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "libu.h"

#ifndef INIT_APPLICATION
#define INIT_APPLICATION "ipc.tapp"
#endif

int main(void) {
    uapi_word_t first, second;
    uapi_word_t grants[] = { IpcEndpointLog, IpcEndpointTime };
    if(uprocess_start_with_services(INIT_APPLICATION, grants, 2, &first) != IpcOk ||
       uprocess_start_with_services(INIT_APPLICATION, grants, 2, &second) != IpcOk || first == second) {
        ulog("error: init could not start applications\n");
        return 1;
    }
    if(uprocess_wait_others() != IpcOk) {
        ulog("error: init could not wait for applications\n");
        return 1;
    }
    return 0;
}
