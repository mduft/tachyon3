/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "boottest.h"

#ifdef TACHYON_TEST_BOOT

#include "log.h"
#include "cmd.h"
#include "string.h"
#include "process.h"
#include "thread.h"
#include "sched.h"
#include "spc.h"
#include "uapi.h"
#include "io.h"

/*
 * Boot test scenarios. The harness (tests/boot.sh) judges the outcome by the
 * QEMU exit status (33 = pass, 35 = abort) and by marker lines on the serial log.
 */

typedef enum {
    ScenarioBasic,          /* user thread does a syscall and exits */
    ScenarioUserNull,       /* user thread touches an unmapped page; must be killed, kernel survives */
    ScenarioUserKernelRead, /* user thread reads kernel memory; must be killed, kernel survives */
    ScenarioUserBadSyscall, /* unknown syscall number; must be rejected, kernel survives */
    ScenarioUserBadPointer, /* syscall with an invalid pointer; must kill the thread only */
    ScenarioKernelNull,     /* kernel thread dereferences NULL; must abort with a backtrace */
    ScenarioKernelStack,    /* kernel thread overflows its stack; must abort */
    ScenarioKernelFatal,    /* kernel thread hits fatal(); must abort */
} scenario_t;

volatile bool boottest_user_abort_expected;

static thread_t* volatile user_thread;
static scenario_t scenario;

static void boottest_start_marker(void);

static void SECTION(SECT_USER_CODE) user_basic(uapi_desc_t const* uapi) {
    uapi->syscall(SysLog, Info, (uintptr_t)"TACHYON_TEST_USER_SYSCALL\n");
    uapi->syscall(SysThrExit, 0, 0);
    uapi->syscall(SysLog, Error, (uintptr_t)"error: user thread survived SysThrExit\n");
}

static void SECTION(SECT_USER_CODE) user_null(uapi_desc_t const* uapi) {
    volatile uint8_t* volatile null_ptr = (volatile uint8_t*)0x10;
    *null_ptr = 1;
    uapi->syscall(SysLog, Error, (uintptr_t)"error: user thread survived a NULL access\n");
}

static void SECTION(SECT_USER_CODE) user_kernel_read(uapi_desc_t const* uapi) {
    volatile uint8_t value = *(volatile uint8_t*)(uintptr_t)&boottest_start;
    uapi->syscall(SysLog, Error, (uintptr_t)"error: user thread survived reading kernel memory\n");
    (void)value;
}

static void SECTION(SECT_USER_CODE) user_bad_syscall(uapi_desc_t const* uapi) {
    uapi->syscall((syscall_t)99, 0, 0);
    uapi->syscall(SysLog, Info, (uintptr_t)"TACHYON_TEST_USER_SYSCALL\n");
    uapi->syscall(SysThrExit, 0, 0);
}

static void SECTION(SECT_USER_CODE) user_bad_pointer(uapi_desc_t const* uapi) {
    uapi->syscall(SysLog, Info, 0xdead0000);
    uapi->syscall(SysLog, Error, (uintptr_t)"error: user thread survived a bad syscall pointer\n");
}

static void kernel_null(uapi_desc_t const* uapi) {
    boottest_start_marker();
    volatile uint8_t* volatile null_ptr = (volatile uint8_t*)0x10;
    *null_ptr = 1;
}

static volatile bool recurse_forever = true;

static void kernel_recurse(volatile uintptr_t depth) {
    volatile uint8_t pad[512];
    pad[0] = (uint8_t)depth;
    if(recurse_forever)
        kernel_recurse(depth + 1);
    pad[1] = pad[0];
}

static void kernel_stack(uapi_desc_t const* uapi) {
    boottest_start_marker();
    kernel_recurse(0);
}

static void kernel_fatal(uapi_desc_t const* uapi) {
    boottest_start_marker();
    fatal("deliberate fatal error\n");
}

static void boottest_start_marker(void) {
    info("TACHYON_TEST_FAULT_BEGIN\n");
}

/* expected final state of the user thread for the user scenarios, or -1 if
 * the scenario ends by aborting the guest. */
static int expected_user_state(void) {
    switch(scenario) {
    case ScenarioBasic:
    case ScenarioUserBadSyscall:
        return Exited;
    case ScenarioUserNull:
    case ScenarioUserKernelRead:
    case ScenarioUserBadPointer:
        return Aborting;
    default:
        return -1;
    }
}

static void test_main(uapi_desc_t const* uapi) {
    if(!thr_current() || thr_current()->parent != core) {
        fatal("boot test: invalid current thread\n");
    }

    int want = expected_user_state();

    /* wait for the scenario to play out. a hang is caught by the
     * runner's timeout, a guest abort by the exit status. */
    while(want < 0 || user_thread->state != (thread_state_t)want) {
        asm volatile("pause");
    }

    info("TACHYON_TEST_PASS\n");
    outl(0x10, 0xf4);
    for(;;) {
        asm volatile("cli; hlt");
    }
}

static scenario_t select_scenario(void) {
    static struct { char const* name; scenario_t id; } const names[] = {
        { "basic", ScenarioBasic },
        { "user-null", ScenarioUserNull },
        { "user-kernel-read", ScenarioUserKernelRead },
        { "user-bad-syscall", ScenarioUserBadSyscall },
        { "user-bad-pointer", ScenarioUserBadPointer },
        { "kernel-null", ScenarioKernelNull },
        { "kernel-stack", ScenarioKernelStack },
        { "kernel-fatal", ScenarioKernelFatal },
    };
    char const prefix[] = "-boottest=";

    for(char const** arg = cmd_get(); *arg; ++arg) {
        if(strncmp(*arg, prefix, sizeof(prefix) - 1) != 0)
            continue;

        for(size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
            if(strcmp(*arg + sizeof(prefix) - 1, names[i].name) == 0)
                return names[i].id;
        }
        fatal("boot test: unknown scenario '%s'\n", *arg);
    }

    return ScenarioBasic;
}

void boottest_start(void) {
    scenario = select_scenario();

    thread_t* test = thr_create(core, test_main, IsolationKernel);
    if(!test) {
        fatal("boot test: failed to create test thread\n");
    }
    sched_add(test);

    thread_start_t user_entry = NULL;
    thread_start_t kernel_entry = NULL;

    switch(scenario) {
    case ScenarioBasic:             user_entry = (thread_start_t)user_basic; break;
    case ScenarioUserNull:          user_entry = (thread_start_t)user_null; break;
    case ScenarioUserKernelRead:    user_entry = (thread_start_t)user_kernel_read; break;
    case ScenarioUserBadSyscall:    user_entry = (thread_start_t)user_bad_syscall; break;
    case ScenarioUserBadPointer:    user_entry = (thread_start_t)user_bad_pointer; break;
    case ScenarioKernelNull:        kernel_entry = (thread_start_t)kernel_null; break;
    case ScenarioKernelStack:       kernel_entry = (thread_start_t)kernel_stack; break;
    case ScenarioKernelFatal:       kernel_entry = (thread_start_t)kernel_fatal; break;
    }

    if(user_entry) {
        boottest_user_abort_expected = (expected_user_state() == Aborting);

        process_t* uproc = prc_new(spc_new(), PrioNormal);
        thread_t* uthr = uproc ? thr_create(uproc, user_entry, IsolationUser) : NULL;
        if(!uthr) {
            fatal("boot test: failed to create user thread\n");
        }
        uthr->priority = PrioKernel; // scheduler only chooses kernel priority currently
        user_thread = uthr;
        sched_add(uthr);
    }

    if(kernel_entry) {
        thread_t* kthr = thr_create(core, kernel_entry, IsolationKernel);
        if(!kthr) {
            fatal("boot test: failed to create kernel thread\n");
        }
        sched_add(kthr);
    }
}

#endif
