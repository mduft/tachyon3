/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "sched.h"
#include "thread.h"
#include "process.h"
#include "log.h"
#include "cpu.h"

static void idle_thread() {
    for(;;)
        asm volatile("sti; hlt" ::: "memory");
}

static void idle_create(uint32_t cpu) {
    thread_t* idle_thr = thr_create(core, idle_thread, IsolationKernel);
    if(!idle_thr)
        fatal("cannot create idle thread\n");

    idle_thr->priority = PrioIdle;
    idle_thr->idle = true;
    idle_thr->idle_cpu = cpu;

    sched_add(idle_thr);
}

void idle_init() {
    size_t count = cpu_discovered_count();
    if(!count) {
        idle_create(cpu_current_id());
        return;
    }
    for(size_t i = 0; i < count; ++i) {
        uint32_t id;
        if(cpu_discovered_id(i, &id) && cpu_locals(id)->online)
            idle_create(id);
    }
}

