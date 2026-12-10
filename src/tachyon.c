/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "tachyon.h"
#include "pmem.h"
#include "log.h"
#include "mboot.h"
#include "spl.h"
#include "rm.h"
#include "extp.h"
#include "mem.h"
#include "spc.h"
#include "process.h"
#include "ksym.h"
#include "intr.h"
#include "kheap.h"
#include "sched.h"
#include "syscall.h"
#include "ipc.h"
#include "string.h"
#include "systime.h"
#include "serial.h"
#include "dyngdt.h"
#include "cga.h"
#include "cpu.h"
#include "pgflt.h"
#include "ioapic.h"
#include "tmr.h"
#include "idle.h"
#include "lifecycle.h"
#include "uapi.h"
#include "vfs.h"
#include "path.h"
#include "cmd.h"
#include "boottest.h"
#include "app.h"
#include "smp.h"
#include "console.h"
#include "power.h"

#include "vmem_mgmt.h"

/**
 * the initial state at boot. contains various boot relevant data,
 * saved by the early entry routine
 */
init_state_t const boot_state;

/**
 * phase 2 of the boot. after stack switch, this will continue.
 */
static void boot_next();

// -- TESTTEST
void test_thr(uapi_desc_t const* uapi) {
    thread_t* thr = thr_current();

    uint64_t start = systime();
    uint64_t stopAfter = 10 * 1000 * 1000;

    while(systime() <= start + stopAfter) {
        uintptr_t x;
        asm volatile("mov %%rsp, %0" : "=m"(x));
        info("%d: hello thread %ld (%p)\n", thr->id, systime(), x);
        systime_stall(10000);
    }
    info("quitting...\n");
}

static char const SECTION(SECT_USER_DATA) test_hello[] = "hello userspace\n";
static char const SECTION(SECT_USER_DATA) test_quit[] = "quitting...\n";
static char const SECTION(SECT_USER_DATA) test_survived[] = "still here?!\n";
void SECTION(SECT_USER_CODE) test_thr2(uapi_desc_t const* uapi) {
    for(int i = 0; i < 1000; ++i) {
        uapi->log(Info, test_hello);
    }
    uapi->log(Info, test_quit);
    uapi->syscall(SysThrExit, 0, 0);
    uapi->log(Error, test_survived);
    return;
}
// -- TESTTEST

void init_subsys(char const* tag, extp_func_t cb, char const* descr) {
    info("initializing %s\n", descr);
    cb();
}

/**
 * Contains the local data required during the boot() function.
 * It is required to have that information in a global scope, since
 * stacks are swapped in between which would doom that informations.
 */
static struct {
    thread_t* init;
    pmem_info_t pmem;
} locals;

void boot() {
    /* Preserve the bootstrap's interrupt-disabled state across nested helpers. */
    intr_disable();
    /* initialize interrupt dispatcher tables as early as possible. */
    intr_init();

    /* setup system call interrupt modes */
    sysc_init();

    /* initialize the serial log early on boot, so we have debug output from
     * nearly the start on */
    serial_log_init();
    serial_port_init(PORT_COM2);

    /* initialize generic pagefault handler */
    pgflt_init();

    /* initialize dynamic GDT lock */
    dyngdt_init_spinlock();

    /* initialize the physical memory. */
    pmem_init();

    /* initialize the command line right after we can allocate memory */
    cmd_init();

    /* initialize the userspace api mappings */
    uapi_init();

    /* initialize logging on the screen */
    cga_init();

    info("tachyon 3.0 built " __TIMESTAMP__ "\n");

    /* initialize the BSP. this creates the initial cpu context and state */
    cpu_bsp_init();

    /* dump IDT information */
    intr_dump_idt();

    /* register system calls */
    ipc_init();
    thr_init();
    sched_init();
    sysc_register_info();

    /* initialize the core process with the current address
     * space, and other relevant data. */
    core = prc_new(spc_current(), PrioKernel);

    if(!core)
        fatal("failed to create core process\n");

    /* initial thread. it is marked as exited (below), as this should
     * never return here. */
    locals.init = thr_create(core, NULL, IsolationKernel);
    locals.init->state = Runnable;
    locals.init->serialized = true;
    locals.init->context->ifda_cnt = thr_ctx_get()->ifda_cnt;
    thr_switch(locals.init);

    /* need to set up a save stack for the kernel level. */
    asm volatile (
        "movq %0,%%rsp; movq %0, %%rbp; pushq $0; pushq $0" :: "d"(locals.init->stack->top - (sizeof(uintptr_t) * 2)) :
    );

    /* after stack switch, jump to another frame that is consistent */
    boot_next();
}

static void boot_next() {
    /* initialize some more */
    ioapic_init();
    console_init();
    rm_init();

    /* Discover topology before starting application processors. */
    cpu_discover();

    /* initialize the kernels system timer. this may rely on
     * platform components (fex. i/o apic)! */
    systime_init();
    power_init();

    /* initialize timer related subsystems. those may rely on
     * the kernel system timesource beeing initialized */
    tmr_init();

    cpu_start_aps();

    info("kernel heap: used bytes: %ld, allocated blocks: %ld\n", kheap.state.used_bytes, kheap.state.block_count);
    locals.pmem = pmem_info();
    info("physical mem: used pages: %ld (%ld kb), free pages: %ld (%ld kb)\n",
        locals.pmem.alloc_pages, (locals.pmem.alloc_pages * PMEM_PAGESIZE) / 1024,
        locals.pmem.free_pages, (locals.pmem.free_pages * PMEM_PAGESIZE) / 1024);

    idle_init();
    lifecycle_init();

    /* initialize virtual filesystem support */
    vfs_init();

#ifdef TACHYON_TEST_BOOT
    boottest_start();
#else
    char const* application = "init.tapp";
    for(char const** argument = cmd_get(); *argument; ++argument)
        if(strncmp(*argument, "-init=", 6) == 0)
            application = *argument + 6;
    if(!app_start_init(application))
        fatal("cannot launch init application\n");
#endif
    prc_enable_shutdown();
    locals.init->state = Exited;
    smp_schedule_aps();
    sched_start();
    fatal("kernel ended unexpectedly.\n");
}
