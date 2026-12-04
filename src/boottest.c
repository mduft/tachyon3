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
#include "app.h"
#include "kheap.h"
#include "vmem.h"
#include "pmem.h"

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
    ScenarioUserKernelPointer, /* syscall cannot read supervisor memory */
    ScenarioBundleFail,     /* missing or malformed initial application */
    ScenarioReapWait,       /* another thread is waiting in a live process */
    ScenarioReapFaultWait,  /* a fault must not destroy another waiting thread */
    ScenarioReapBusy,       /* cleanup must not wait for all runnable threads */
    ScenarioReapRepeat,     /* repeated process lifetimes return physical memory */
    ScenarioKernelNull,     /* kernel thread dereferences NULL; must abort with a backtrace */
    ScenarioKernelStack,    /* kernel thread overflows its stack; must abort */
    ScenarioKernelFatal,    /* kernel thread hits fatal(); must abort */
} scenario_t;

volatile bool boottest_user_abort_expected;

static scenario_t scenario;
static pid_t user_pid;
static pid_t bundle_pid;
static size_t user_reaped;
static size_t bundle_reaped;
static thread_t* waiting_thread;
static bool waiting_checked;
static uintptr_t freed_kernel_stack;
static pid_t busy_pid;
static size_t busy_reaped;
static bool busy_checked;
static size_t waiting_pages;
static size_t repeat_pages;

static void boottest_start_marker(void);

static char const SECTION(SECT_USER_DATA) msg_syscall[] = "TACHYON_TEST_USER_SYSCALL\n";
static char const SECTION(SECT_USER_DATA) msg_format[] = "TACHYON_TEST_FORMAT_%s\n";
static char const SECTION(SECT_USER_DATA) msg_exit[] = "error: user thread survived SysThrExit\n";
static char const SECTION(SECT_USER_DATA) msg_null[] = "error: user thread survived a NULL access\n";
static char const SECTION(SECT_USER_DATA) msg_kernel[] = "error: user thread survived reading kernel memory\n";
static char const SECTION(SECT_USER_DATA) msg_pointer[] = "error: user thread survived a bad syscall pointer\n";
static char const SECTION(SECT_USER_DATA) msg_busy[] = "TACHYON_TEST_BUSY_DONE\n";

static void SECTION(SECT_USER_CODE) user_basic(uapi_desc_t const* uapi) {
    uapi->syscall(SysLog, Info, (uintptr_t)msg_syscall);
    uapi->syscall(SysLog, Info, (uintptr_t)msg_format);
    uapi->syscall(SysThrExit, 0, 0);
    uapi->syscall(SysLog, Error, (uintptr_t)msg_exit);
}

static void SECTION(SECT_USER_CODE) user_busy(uapi_desc_t const* uapi) {
    for(volatile unsigned long i = 0; i < 10000000; ++i)
        asm volatile("pause");
    uapi->syscall(SysLog, Info, (uintptr_t)msg_busy);
}

static void SECTION(SECT_USER_CODE) user_null(uapi_desc_t const* uapi) {
    volatile uint8_t* volatile null_ptr = (volatile uint8_t*)0x10;
    *null_ptr = 1;
    uapi->syscall(SysLog, Error, (uintptr_t)msg_null);
}

static void SECTION(SECT_USER_CODE) user_kernel_read(uapi_desc_t const* uapi) {
    volatile uint8_t value = *(volatile uint8_t*)(uintptr_t)&boottest_start;
    uapi->syscall(SysLog, Error, (uintptr_t)msg_kernel);
    (void)value;
}

static void SECTION(SECT_USER_CODE) user_bad_syscall(uapi_desc_t const* uapi) {
    uapi->syscall((syscall_t)99, 0, 0);
    uapi->syscall(SysLog, Info, (uintptr_t)msg_syscall);
    uapi->syscall(SysThrExit, 0, 0);
}

static void SECTION(SECT_USER_CODE) user_bad_pointer(uapi_desc_t const* uapi) {
    uapi->syscall(SysLog, Info, 0xdead0000);
    uapi->syscall(SysLog, Error, (uintptr_t)msg_pointer);
}

static void SECTION(SECT_USER_CODE) user_kernel_pointer(uapi_desc_t const* uapi) {
    uapi->syscall(SysLog, Info, (uintptr_t)&boottest_start);
    uapi->syscall(SysLog, Error, (uintptr_t)msg_pointer);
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
    case ScenarioReapWait:
    case ScenarioReapBusy:
    case ScenarioReapRepeat:
        return Exited;
    case ScenarioUserNull:
    case ScenarioUserKernelRead:
    case ScenarioUserBadPointer:
    case ScenarioUserKernelPointer:
    case ScenarioReapFaultWait:
        return Aborting;
    default:
        return -1;
    }
}

void boottest_thread_reaped(thread_t const* thread) {
    pid_t pid = thread->parent->id;
    thread_state_t state = thread->state;
    if(pid == core->id) {
        freed_kernel_stack = thread->stack->mapped;
        return;
    } else if(pid == user_pid) {
        int want = scenario == ScenarioReapFaultWait && thread->id == 1
            ? Exited : expected_user_state();
        if(state != (thread_state_t)want)
            fatal("boot test: unexpected user thread state\n");
        ++user_reaped;
    } else if(pid == bundle_pid) {
        if(state != Exited)
            fatal("boot test: bundle thread aborted\n");
        ++bundle_reaped;
    } else if(pid == busy_pid) {
        if(state != Exited)
            fatal("boot test: busy thread aborted\n");
        ++busy_reaped;
    } else {
        fatal("boot test: reaped unexpected process\n");
    }
}

void boottest_lifecycle(void) {
    if(scenario == ScenarioReapBusy && user_reaped == 1 && busy_reaped == 0) {
        if(prc_user_count() != 1)
            fatal("boot test: busy process count incorrect\n");
        if(busy_checked)
            fatal("boot test: lifecycle ran without pending cleanup\n");
        busy_checked = true;
    }
    if(waiting_thread && user_reaped == 1) {
        if(prc_user_count() != 1 || user_reaped != 1)
            fatal("boot test: waiting thread did not keep process alive\n");
        spc_t space = spc_new();
        if(!space || !freed_kernel_stack || vmem_resolve(space, (void*)freed_kernel_stack))
            fatal("boot test: reaped kernel stack was remapped\n");
        spc_delete(space);
        waiting_pages = pmem_info().alloc_pages;
        waiting_checked = true;
        waiting_thread->state = Runnable;
        waiting_thread = NULL;
    }
    if(scenario == ScenarioReapRepeat && user_reaped == 1 && prc_user_count() == 0) {
        size_t pages = pmem_info().alloc_pages;
        if(bundle_reaped == 1)
            repeat_pages = pages;
        else if(bundle_reaped > 1 && pages != repeat_pages)
            fatal("boot test: process cleanup leaked physical pages\n");
        if(bundle_reaped < 4) {
            thread_t* bundle = app_start("hello.tapp");
            if(!bundle)
                fatal("boot test: cannot launch repeated bundle\n");
            bundle_pid = bundle->parent->id;
        }
    }
}

void boottest_shutdown(void) {
    bool waiting_scenario = scenario == ScenarioReapWait || scenario == ScenarioReapFaultWait;
    size_t expected_threads = waiting_scenario ? 2 : 1;
    if(prc_user_count() != 0 || user_reaped != expected_threads ||
       bundle_reaped != (scenario == ScenarioBasic ? 1 : scenario == ScenarioReapRepeat ? 4 : 0) ||
       busy_reaped != (scenario == ScenarioReapBusy ? 1 : 0) ||
       (scenario == ScenarioReapBusy && !busy_checked) ||
       (waiting_scenario && (!waiting_checked || waiting_pages < pmem_info().alloc_pages + 3)))
        fatal("boot test: incorrect process cleanup at shutdown\n");
    info("TACHYON_TEST_REAPED\n");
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
        { "user-kernel-pointer", ScenarioUserKernelPointer },
        { "bundle-fail", ScenarioBundleFail },
        { "reap-wait", ScenarioReapWait },
        { "reap-fault-wait", ScenarioReapFaultWait },
        { "reap-busy", ScenarioReapBusy },
        { "reap-repeat", ScenarioReapRepeat },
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

    if(scenario == ScenarioBundleFail) {
        if(app_start("hello.tapp"))
            fatal("boot test: invalid bundle was accepted\n");
        info("TACHYON_TEST_PASS\n");
        outl(0x10, 0xf4);
        for(;;)
            asm volatile("cli; hlt");
    }

    if(scenario == ScenarioBasic) {
        thread_t* bundle_thread = app_start("hello.tapp");
        if(!bundle_thread)
            fatal("boot test: failed to launch bundle\n");
        bundle_pid = bundle_thread->parent->id;
        if(list_size(bundle_thread->parent->threads) != 1)
            fatal("boot test: application thread not registered\n");

        /* Grow the kernel heap after creating the application's address space. */
        volatile uint8_t* allocation = kheap_alloc(64 * 1024);
        if(!allocation)
            fatal("boot test: cannot grow kernel heap\n");
        allocation[64 * 1024 - 1] = 0x5a;
        spc_t previous = spc_current();
        spc_switch(bundle_thread->parent->space);
        if(allocation[64 * 1024 - 1] != 0x5a)
            fatal("boot test: kernel heap not shared\n");
        spc_switch(previous);
        kheap_free((void*)allocation);

        spc_t disposable = spc_new();
        process_t* process = disposable ? prc_new(disposable, PrioNormal) : NULL;
        if(!process)
            fatal("boot test: cannot create disposable process\n");
        prc_destroy(process);
    }

    thread_start_t user_entry = NULL;
    thread_start_t kernel_entry = NULL;

    switch(scenario) {
    case ScenarioBasic:             user_entry = (thread_start_t)user_basic; break;
    case ScenarioUserNull:          user_entry = (thread_start_t)user_null; break;
    case ScenarioUserKernelRead:    user_entry = (thread_start_t)user_kernel_read; break;
    case ScenarioUserBadSyscall:    user_entry = (thread_start_t)user_bad_syscall; break;
    case ScenarioUserBadPointer:    user_entry = (thread_start_t)user_bad_pointer; break;
    case ScenarioUserKernelPointer: user_entry = (thread_start_t)user_kernel_pointer; break;
    case ScenarioReapWait:          user_entry = (thread_start_t)user_basic; break;
    case ScenarioReapFaultWait:     user_entry = (thread_start_t)user_null; break;
    case ScenarioReapBusy:          user_entry = (thread_start_t)user_basic; break;
    case ScenarioReapRepeat:        user_entry = (thread_start_t)user_basic; break;
    case ScenarioBundleFail:       break;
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
        uthr->priority = PrioKernel;
        user_pid = uproc->id;
        sched_add(uthr);
        if(scenario == ScenarioReapWait || scenario == ScenarioReapFaultWait) {
            waiting_thread = thr_create(uproc, user_basic, IsolationUser);
            if(!waiting_thread)
                fatal("boot test: cannot create waiting thread\n");
            waiting_thread->state = Waiting;
            sched_add(waiting_thread);
        }
        if(scenario == ScenarioReapBusy) {
            process_t* busy_process = prc_new(spc_new(), PrioNormal);
            thread_t* busy = busy_process ? thr_create(busy_process, user_busy, IsolationUser) : NULL;
            if(!busy)
                fatal("boot test: cannot create busy process\n");
            busy_pid = busy_process->id;
            sched_add(busy);
        }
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
