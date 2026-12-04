/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "sched.h"
#include "thread.h"
#include "process.h"
#include "log.h"

static void idle_thread() {
    for(;;)
        asm volatile("sti; hlt" ::: "memory");
}

void idle_init() {
    thread_t* idle_thr = thr_create(core, idle_thread, IsolationKernel);
    if(!idle_thr)
        fatal("cannot create idle thread\n");

    idle_thr->priority = PrioIdle;

    sched_add(idle_thr);
}

