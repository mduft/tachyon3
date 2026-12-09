/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "libu.h"

#ifndef INIT_APPLICATION
#define INIT_APPLICATION "ipc.tapp"
#endif

int main(void) {
    uapi_word_t first, second;
    if(uprocess_start(INIT_APPLICATION, &first) != IpcOk ||
       uprocess_start(INIT_APPLICATION, &second) != IpcOk || first == second) {
        ulog("error: init could not start applications\n");
        return 1;
    }
    if(uprocess_wait_others() != IpcOk) {
        ulog("error: init could not wait for applications\n");
        return 1;
    }
    return 0;
}
