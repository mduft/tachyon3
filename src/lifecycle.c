/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "lifecycle.h"
#include "sched.h"
#include "process.h"
#include "thread.h"
#include "intr.h"
#include "log.h"
#include "smp.h"
#include "power.h"
#ifdef TACHYON_TEST_BOOT
#include "boottest.h"
#endif

static void lifecycle_thread(struct _tag_uapi_desc_t const* uapi) {
    for(;;) {
        /* The kernel lock is released only after the old interrupt handler
         * has finished using its context, including on another CPU. */
        thread_t* thread;
        while((thread = sched_take_terminated()) != NULL) {
            process_t* process = thread->parent;
#ifdef TACHYON_TEST_BOOT
            boottest_thread_reaped(thread);
#endif
            thr_delete(thread);
            if(process != core && list_size(process->threads) == 0)
                prc_destroy(process);
        }
#ifdef TACHYON_TEST_BOOT
        boottest_lifecycle();
#endif
        intr_disable();
        if(prc_begin_shutdown()) {
            smp_halt_aps();
            power_execute();
            info("no user processes remain; halting kernel\n");
#ifdef TACHYON_TEST_BOOT
            boottest_shutdown();
#endif
            asm volatile(
                ".global tachyon_halt_loop\n"
                "tachyon_halt_loop: hlt\n"
                "jmp tachyon_halt_loop\n" ::: "memory");
            __builtin_unreachable();
        }
        intr_enable(true);
        sched_lifecycle_wait();
    }
}

void lifecycle_init(void) {
    thread_t* thread = thr_create(core, lifecycle_thread, IsolationKernel);
    if(!thread)
        fatal("cannot create lifecycle thread\n");
    thread->state = Waiting;
    thread->serialized = true;
    sched_add(thread);
    sched_set_lifecycle(thread);
}
