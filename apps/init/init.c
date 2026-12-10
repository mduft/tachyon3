/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "libu.h"

int main(void) {
#ifdef INIT_APPLICATION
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
#else
    uapi_word_t shell;
    uapi_word_t grants[] = {
        IpcEndpointLog, IpcEndpointTime, IpcEndpointProcess,
        IpcEndpointConsole, IpcEndpointPower, IpcEndpointVfs
    };
    if(uprocess_start_with_services("shell.tapp", grants, 6, &shell) != IpcOk ||
       uprocess_wait(shell) != IpcOk) {
        ulog("error: init could not run shell\n");
        return 1;
    }
    return 0;
#endif
}
