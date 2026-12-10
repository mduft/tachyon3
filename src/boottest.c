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
#include "mem.h"
#include "vmem.h"
#include "pmem.h"
#include "ldsym.h"
#include "extp.h"
#include "ipc.h"
#include "cpu.h"
#include "lapic.h"
#include "smp.h"
#include "systime.h"
#include "spl.h"
#include "intr.h"
#include "tlb.h"
#include "vmem_mgmt.h"
#include "paging.h"
#include "tsc.h"
#include "time_math.h"
#include "tmr.h"

#define TEST_ENDPOINT 97u

static bool* smp_seen;
static size_t smp_seen_count;
static pid_t* smp_pids;
static process_t** smp_process_ptrs;
static size_t smp_processes;
static size_t smp_reaped;
static bool smp_parallel;
static bool smp_shared;
static bool smp_shared_parallel;
static bool channel_ready;
static bool kernel_smp_done;
static uint32_t kernel_smp_ap;
static uint32_t kernel_smp_bsp;
static bool tlb_reader_ready;
static bool tlb_reader_done;
static process_t* tlb_process;
static phys_addr_t tlb_old_page;
static phys_addr_t tlb_new_page;
static unsigned int parallel_active;
static unsigned int parallel_done;
static unsigned int parallel_records;
static thread_t* remote_thread;
static phys_addr_t remote_page;

static ipc_status_t test_ipc_service(ipc_message_t* message) {
    if(message->method == 2 && smp_seen) {
        if(smp_shared && thr_current()->parent->scheduled > 1)
            smp_shared_parallel = true;
        size_t active = 0;
        for(size_t i = 0; i < smp_processes; ++i)
            if(smp_process_ptrs[i] && smp_process_ptrs[i]->scheduled)
                ++active;
        if(active > 1)
            smp_parallel = true;
        uint32_t current = cpu_current_id();
        for(size_t i = 0; i < cpu_discovered_count(); ++i) {
            uint32_t id;
            if(cpu_discovered_id(i, &id) && id == current && !lapic_is_bsp() && !smp_seen[i]) {
                smp_seen[i] = true;
                ++smp_seen_count;
                info("TACHYON_TEST_AP_USER_%d\n", id);
                break;
            }
        }
    }
    if(message->method == 3)
        channel_ready = true;
    if(message->method == 6) {
        APIC_REG(APIC_REG_LVT_TIMER) |= APIC_TIMER_MASKED;
        tlb_reader_ready = true;
        sched_wake((uintptr_t)&tlb_reader_ready);
    }
    if(message->method == 7) {
        APIC_REG(APIC_REG_LVT_TIMER) &= ~APIC_TIMER_MASKED;
        tlb_reader_done = true;
    }
    if(message->method == 8)
        APIC_REG(APIC_REG_LVT_TIMER) |= APIC_TIMER_MASKED;
    if(message->method == 9) {
        /* Service dispatch serializes this observation with receive registration. */
        uintptr_t handle = message->value;
        message->value = 0;
        for(list_node_t* node = list_begin(thr_current()->parent->threads); node; node = node->next) {
            thread_t const* thread = (thread_t const*)node->data;
            if(thread->ipc_operation == SysIpcRecv && thread->ipc_handle == handle) {
                message->value = 1;
                break;
            }
        }
        return IpcOk;
    }
    message->value = message->method == 2 ? smp_seen_count == smp_parked_count() :
                     message->method == 4 ? channel_ready :
                     message->method == 5 ? __atomic_load_n(&kernel_smp_done, __ATOMIC_ACQUIRE) : TEST_ENDPOINT;
    return IpcOk;
}

static ipc_service_desc_t const test_ipc_desc = {
    .endpoint = TEST_ENDPOINT,
    .handler = test_ipc_service,
};

static ipc_service_desc_t const* test_ipc_extp(void) {
    return &test_ipc_desc;
}

INSTALL_EXTENSION(EXTP_IPC_SERVICE, test_ipc_extp, "boot test")

static void boottest_grant(process_t* process) {
    if(process && (!ipc_grant(process, IpcEndpointLog) ||
                   !ipc_grant(process, IpcEndpointTime) ||
                   !ipc_grant(process, TEST_ENDPOINT)))
        fatal("boot test: cannot grant IPC services\n");
}

/*
 * Boot test scenarios. The harness (tests/boot.sh) judges the outcome by the
 * QEMU exit status (33 = pass, 35 = abort) and by marker lines on the serial log.
 */

typedef enum {
    ScenarioBasic,          /* user thread does a syscall and exits */
    ScenarioSmp,            /* user threads execute and call services on APs */
    ScenarioSmpShared,      /* multiple threads execute in one address space */
    ScenarioKernelSmp,      /* kernel thread migrates between BSP and AP */
    ScenarioKernelLockSchedule, /* scheduling with a spinlock must fail */
    ScenarioKernelLockScope, /* acquiring kernel ownership inside a resource lock must fail */
    ScenarioTlb,            /* remote user translation invalidation */
    ScenarioKernelParallel, /* ordinary kernel computation and services overlap */
    ScenarioKernelScopeSchedule, /* scheduling inside shared-kernel scope must fail */
    ScenarioRemoteThread,   /* wake and terminate a remotely running thread */
    ScenarioChannel,        /* bounded FIFO, blocked send/receive, peer closure */
    ScenarioChannelCancel,  /* another thread closes a blocked operation's handle */
    ScenarioUserNull,       /* user thread touches an unmapped page; must be killed, kernel survives */
    ScenarioUserKernelRead, /* user thread reads kernel memory; must be killed, kernel survives */
    ScenarioUserBadSyscall, /* unknown syscall number; must be rejected, kernel survives */
    ScenarioUserBadPointer, /* syscall with an invalid pointer; must kill the thread only */
    ScenarioUserKernelPointer, /* syscall cannot read supervisor memory */
    ScenarioUserReadOnlyIpc, /* IPC replies must not write read-only memory */
    ScenarioUserIpcPayload, /* IPC payload crosses into unmapped memory */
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

static void boottest_cpu_locals(void) {
    size_t count = cpu_discovered_count();
    if(!count)
        return;
    thr_context_t* current = thr_ctx_get();
    for(size_t i = 0; i < count; ++i) {
        uint32_t id;
        if(!cpu_discovered_id(i, &id))
            fatal("boot test: missing CPU ID\n");
        cpu_locals_t* local = cpu_locals(id);
        if(!local || !local->context)
            fatal("boot test: missing CPU-local context\n");
        if((id == cpu_current_id()) != (local->context == current))
            fatal("boot test: incorrect BSP context\n");
        if(id != cpu_current_id() && local->context->thread)
            fatal("boot test: AP bootstrap context has a thread\n");
        for(size_t j = 0; j < i; ++j) {
            uint32_t other;
            if(!cpu_discovered_id(j, &other))
                fatal("boot test: missing CPU ID\n");
            cpu_locals_t* previous = cpu_locals(other);
            if(previous == local || previous->context == local->context)
                fatal("boot test: CPUs share bootstrap state\n");
        }
    }
    info("TACHYON_TEST_CPU_LOCALS\n");
}

static char const SECTION(SECT_USER_DATA) msg_syscall[] = "TACHYON_TEST_USER_SYSCALL\n";
static char const SECTION(SECT_USER_DATA) msg_format[] = "TACHYON_TEST_FORMAT_%s\n";
static char const SECTION(SECT_USER_DATA) msg_exit[] = "error: user thread survived SysThrExit\n";
static char const SECTION(SECT_USER_DATA) msg_null[] = "error: user thread survived a NULL access\n";
static char const SECTION(SECT_USER_DATA) msg_kernel[] = "error: user thread survived reading kernel memory\n";
static char const SECTION(SECT_USER_DATA) msg_pointer[] = "error: user thread survived a bad syscall pointer\n";
static char const SECTION(SECT_USER_DATA) msg_busy[] = "TACHYON_TEST_BUSY_DONE\n";
static char const SECTION(SECT_USER_DATA) channel_name[] = "test.channel";
static char const SECTION(SECT_USER_DATA) msg_channel_creator[] = "TACHYON_TEST_IPC_CREATOR\n";
static char const SECTION(SECT_USER_DATA) msg_channel_peer[] = "TACHYON_TEST_IPC_PEER\n";
static char const SECTION(SECT_USER_DATA) msg_channel_error[] = "error: IPC channel test failed\n";
static char const SECTION(SECT_USER_DATA) msg_channel_cancelled[] = "TACHYON_TEST_IPC_CANCELLED\n";

static void SECTION(SECT_USER_CODE) user_extended_set(uintptr_t value) {
    uint32_t mxcsr = 0x1f80 | (((value >> 20) & 3) << 13);
    uint16_t control = 0x037f | (((value >> 20) & 3) << 10);
    asm volatile("ldmxcsr %0; fldcw %1; fildq %2; movq %3, %%xmm0"
                 :: "m"(mxcsr), "m"(control), "m"(value), "r"(value) : "memory");
}

static bool SECTION(SECT_USER_CODE) user_extended_check(uintptr_t value) {
    uintptr_t xmm, x87;
    uint32_t mxcsr;
    uint16_t control;
    asm volatile("movq %%xmm0, %0; fistpq %1; fildq %4; stmxcsr %2; fnstcw %3"
                 : "=r"(xmm), "=m"(x87), "=m"(mxcsr), "=m"(control)
                 : "m"(value) : "memory");
    return xmm == value && x87 == value &&
        mxcsr == (0x1f80 | (((value >> 20) & 3) << 13)) &&
        control == (0x037f | (((value >> 20) & 3) << 10));
}

static void SECTION(SECT_USER_CODE) user_smp(uapi_desc_t const* uapi) {
    ipc_message_t message;
    user_extended_set((uintptr_t)&message);
    message.version = IPC_MESSAGE_VERSION;
    message.method = 2;
    message.length = 0;
    message.value = 0;
    for(size_t round = 0; round < 4;) {
        if(uapi->syscall(SysIpcCall, TEST_ENDPOINT, (uintptr_t)&message) != IpcOk)
            uapi->log(Error, msg_pointer);
        for(volatile size_t i = 0; i < 100000; ++i)
            asm volatile("pause");
        uapi->syscall(SysYield, 0, 0);
        if(!user_extended_check((uintptr_t)&message))
            uapi->log(Error, msg_pointer);
        if(message.value)
            ++round;
    }
}

static void SECTION(SECT_USER_CODE) user_kernel_smp_wait(uapi_desc_t const* uapi) {
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = 5;
    message.length = 0;
    message.value = 0;
    do {
        if(uapi->syscall(SysIpcCall, TEST_ENDPOINT, (uintptr_t)&message) != IpcOk)
            uapi->log(Error, msg_pointer);
        uapi->syscall(SysYield, 0, 0);
    } while(!message.value);
}

static void kernel_smp_thread(uapi_desc_t const* uapi) {
    thread_t* self = thr_current();
    spinlock_t lock;
    spl_init(&lock);
    if(!intr_state())
        fatal("boot test: kernel thread started with interrupts disabled\n");
    spl_lock(&lock);
    if(intr_state() || spl_try_lock(&lock) || intr_state())
        fatal("boot test: spinlock did not preserve interrupt disable\n");
    spl_unlock(&lock);
    if(!intr_state() || !spl_try_lock(&lock) || intr_state())
        fatal("boot test: spinlock did not restore interrupt state\n");
    spl_unlock(&lock);
    intr_disable();
    spl_lock(&lock);
    spl_unlock(&lock);
    if(intr_state())
        fatal("boot test: spinlock enabled nested interrupts\n");
    intr_enable(true);
    for(size_t i = 0; i < cpu_discovered_count(); ++i) {
        uint32_t id;
        if(!cpu_discovered_id(i, &id) || id == kernel_smp_bsp || !cpu_locals(id)->online)
            continue;
        uint32_t targets[] = { id, kernel_smp_bsp, id };
        for(size_t j = 0; j < sizeof(targets) / sizeof(targets[0]); ++j) {
            self->test_cpu = targets[j];
            self->test_pinned = true;
            while(cpu_current_id() != targets[j])
                uapi->syscall(SysYield, 0, 0);
        }
    }
    self->test_pinned = false;
    __atomic_store_n(&kernel_smp_done, true, __ATOMIC_RELEASE);
    info("TACHYON_TEST_KERNEL_MIGRATION\n");
}

static void SECTION(SECT_USER_CODE) user_tlb_reader(uapi_desc_t const* uapi) {
    volatile uintptr_t* page = (volatile uintptr_t*)0x400000;
    if(*page != 0x11)
        uapi->log(Error, msg_pointer);
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = 6;
    message.length = 0;
    message.value = 0;
    if(uapi->syscall(SysIpcCall, TEST_ENDPOINT, (uintptr_t)&message) != IpcOk)
        uapi->log(Error, msg_pointer);
    while(*page == 0x11)
        asm volatile("pause");
    if(*page != 0x22)
        uapi->log(Error, msg_pointer);
    message.method = 7;
    if(uapi->syscall(SysIpcCall, TEST_ENDPOINT, (uintptr_t)&message) != IpcOk)
        uapi->log(Error, msg_pointer);
}

static void SECTION(SECT_USER_CODE) user_remote_thread(uapi_desc_t const* uapi) {
    uapi->log(Info, msg_syscall);
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = 8;
    message.length = 0;
    message.value = 0;
    if(uapi->syscall(SysIpcCall, TEST_ENDPOINT, (uintptr_t)&message) != IpcOk)
        uapi->log(Error, msg_pointer);
    uintptr_t* heartbeat = (uintptr_t*)0x400000;
    for(;;)
        __atomic_add_fetch(heartbeat, 1, __ATOMIC_RELAXED);
}

static void kernel_remote_thread(uapi_desc_t const* uapi) {
    uint64_t start = tsc_read();
    bool acquired;
    for(;;) {
        acquired = intr_kernel_begin();
        uintptr_t* heartbeat = vmem_mgmt_map(remote_page);
        bool executing = __atomic_load_n(heartbeat, __ATOMIC_RELAXED) != 0;
        vmem_mgmt_unmap(heartbeat);
        if(executing && remote_thread->running && remote_thread->running_cpu == kernel_smp_ap)
            break;
        intr_kernel_end(&acquired);
        if(tsc_read() - start > tsc_hz() * 5)
            fatal("boot test: remote thread did not start\n");
        uapi->syscall(SysYield, 0, 0);
    }
    uintptr_t* heartbeat = vmem_mgmt_map(remote_page);
    uintptr_t before = __atomic_load_n(heartbeat, __ATOMIC_RELAXED);
    while(__atomic_load_n(heartbeat, __ATOMIC_RELAXED) == before) {
        if(tsc_read() - start > tsc_hz() * 5)
            fatal("boot test: remote thread did not execute\n");
        asm volatile("pause");
    }
    vmem_mgmt_unmap(heartbeat);
    sched_wait(remote_thread, (uintptr_t)&remote_thread);
    sched_wake((uintptr_t)&remote_thread);
    sched_wake((uintptr_t)&remote_thread);
    if(!remote_thread->running || remote_thread->ready_queued || remote_thread->state != Runnable)
        fatal("boot test: remote wake duplicated a running thread\n");
    thr_exit(remote_thread);
    thr_exit(remote_thread);
    if(!remote_thread->running || remote_thread->ready_queued || remote_thread->state != Exited)
        fatal("boot test: remote thread retired before context handoff\n");
    info("TACHYON_TEST_REMOTE_THREAD\n");
    intr_kernel_end(&acquired);
}

static void kernel_tlb_writer(uapi_desc_t const* uapi) {
    intr_disable();
    bool acquired = intr_kernel_begin();
    bool wait = !tlb_reader_ready;
    if(wait)
        sched_wait(thr_current(), (uintptr_t)&tlb_reader_ready);
    intr_kernel_end(&acquired);
    if(wait) {
        uapi->syscall(SysSchedule, 0, 0);
    }
    intr_enable(true);
    acquired = intr_kernel_begin();
    uintptr_t* pd = NULL;
    uintptr_t* pt = NULL;
    size_t ipd, ipt;
    if(vmem_mgmt_split(tlb_process->space, 0x400000, &pd, &pt, &ipd, &ipt, 0, 0) != SplitSuccess ||
       !pt || (pt[ipt] & VM_ENTRY_FLAG_MASK) != tlb_old_page)
        fatal("boot test: missing remote TLB mapping\n");
    pt[ipt] = tlb_new_page | PG_PRESENT | PG_USER | PG_WRITABLE;
    vmem_mgmt_unmap(pt);
    vmem_mgmt_unmap(pd);
    tlb_shootdown();
    uint64_t start = tsc_read();
    cpu_locals_t* reader = cpu_locals(kernel_smp_ap);
    while(!__atomic_load_n(&reader->test_kernel_waiting, __ATOMIC_ACQUIRE)) {
        if(tsc_read() - start > tsc_hz() * 5)
            fatal("boot test: remote CPU did not enter kernel wait\n");
        asm volatile("pause");
    }
    tlb_shootdown();
    pmem_free(tlb_old_page, PAGE_SIZE_4K);
    intr_kernel_end(&acquired);
}

static unsigned int parallel_timer_done;

static void kernel_parallel_timer(void) {
    if(!lapic_is_bsp())
        fatal("boot test: generic timer ran on an AP\n");
    __atomic_add_fetch(&parallel_timer_done, 1, __ATOMIC_RELEASE);
}

static void kernel_parallel_log(char const* record) {
    if(*record != '[')
        return;
    while(*record && *record != ']')
        ++record;
    if(strcmp(record, "] info:  TACHYON_TEST_KERNEL_RECORD\n") == 0)
        __atomic_add_fetch(&parallel_records, 1, __ATOMIC_RELAXED);
}

static void kernel_parallel_worker(uapi_desc_t const* uapi) {
    intr_disable();
    uint32_t cpu = cpu_current_id();
    if(cpu_locals(cpu)->kernel_locked)
        fatal("boot test: ordinary kernel computation remains serialized\n");
    __atomic_add_fetch(&parallel_active, 1, __ATOMIC_ACQ_REL);
    uint64_t start = tsc_read();
    while(__atomic_load_n(&parallel_active, __ATOMIC_ACQUIRE) < 2) {
        if(tsc_read() - start > tsc_hz() * 5)
            fatal("boot test: ordinary kernel workers did not overlap\n");
        asm volatile("pause");
    }
    intr_enable(true);
    uint64_t previous = systime();
    for(size_t round = 0; round < 16; ++round) {
        size_t length = 8192 + round * 1024;
        uint8_t* memory = kheap_alloc(length);
        if(!memory)
            fatal("boot test: concurrent kernel allocation failed\n");
        memset(memory, (uint8_t)round, length);
        uapi->syscall(SysYield, 0, 0);
        for(size_t i = 0; i < length; ++i)
            if(memory[i] != (uint8_t)round)
                fatal("boot test: private kernel allocation corrupted\n");
        kheap_free(memory);
        phys_addr_t page = pmem_alloc(PAGE_SIZE_4K, PAGE_SIZE_4K);
        if(!page)
            fatal("boot test: concurrent physical allocation failed\n");
        pmem_free(page, PAGE_SIZE_4K);
        spc_t space = spc_new();
        if(!space)
            fatal("boot test: concurrent address-space creation failed\n");
        spc_delete(space);
        if(!ipc_grant(core, IpcEndpointTime) || !ipc_has_access(core, IpcEndpointTime))
            fatal("boot test: concurrent IPC grant failed\n");
        uint64_t current = systime();
        if(current < previous)
            fatal("boot test: kernel clock moved backward\n");
        previous = current;
        info("kernel worker %u round %lu\n", cpu, round);
        info("TACHYON_TEST_KERNEL_RECORD\n");
    }
    if(!tmr_schedule(kernel_parallel_timer, 1000, true))
        fatal("boot test: concurrent timer registration failed\n");
    start = tsc_read();
    while(__atomic_load_n(&parallel_timer_done, __ATOMIC_ACQUIRE) < 2) {
        if(tsc_read() - start > tsc_hz() * 5)
            fatal("boot test: AP timer registration did not complete\n");
        uapi->syscall(SysYield, 0, 0);
    }
    if(cpu_current_id() != cpu)
        fatal("boot test: pinned parallel worker migrated\n");
    if(__atomic_add_fetch(&parallel_done, 1, __ATOMIC_ACQ_REL) == 2) {
        if(__atomic_load_n(&parallel_records, __ATOMIC_RELAXED) != 32)
            fatal("boot test: concurrent log records were interleaved\n");
        __atomic_store_n(&kernel_smp_done, true, __ATOMIC_RELEASE);
        info("TACHYON_TEST_KERNEL_PARALLEL\n");
    }
}

static void SECTION(SECT_USER_CODE) channel_request(ipc_open_t* request) {
    request->version = IPC_MESSAGE_VERSION;
    request->handle = 0;
    for(size_t i = 0; i < sizeof(request->name); ++i)
        request->name[i] = i < sizeof(channel_name) ? channel_name[i] : 0;
}

static bool SECTION(SECT_USER_CODE) channel_control(uapi_desc_t const* uapi,
                                                     uapi_word_t method, uapi_word_t argument,
                                                     uapi_word_t* value) {
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = method;
    message.length = 0;
    message.value = argument;
    if(uapi->syscall(SysIpcCall, TEST_ENDPOINT, (uintptr_t)&message) != IpcOk)
        return false;
    *value = message.value;
    return true;
}

static bool SECTION(SECT_USER_CODE) channel_wait(uapi_desc_t const* uapi,
                                                 uapi_word_t method, uapi_word_t argument) {
    uapi_word_t ready = 0;
    while(!ready) {
        if(!channel_control(uapi, method, argument, &ready))
            return false;
        if(!ready)
            uapi->syscall(SysYield, 0, 0);
    }
    return true;
}

static void SECTION(SECT_USER_CODE) user_channel_creator(uapi_desc_t const* uapi) {
    ipc_open_t request;
    channel_request(&request);
    if(uapi->syscall(SysIpcOpen, (uintptr_t)&request, 0) != IpcNotFound)
        goto failed;
    if(uapi->syscall(SysIpcCreate, (uintptr_t)&request, 0) != IpcOk)
        goto failed;
    uintptr_t handle = request.handle;
    if(uapi->syscall(SysIpcCreate, (uintptr_t)&request, 0) != IpcAlreadyExists)
        goto failed;
    ipc_io_t io;
    io.flags = IPC_NONBLOCK;
    if(uapi->syscall(SysIpcRecv, handle, (uintptr_t)&io) != IpcWouldBlock)
        goto failed;
    io.message.version = IPC_MESSAGE_VERSION;
    io.message.method = 17;
    io.message.length = 1;
    io.message.data[0] = 0x5a;
    for(size_t i = 0; i < IPC_QUEUE_DEPTH; ++i) {
        io.message.value = i;
        if(uapi->syscall(SysIpcSend, handle, (uintptr_t)&io) != IpcOk)
            goto failed;
    }
    io.message.value = IPC_QUEUE_DEPTH;
    if(uapi->syscall(SysIpcSend, handle, (uintptr_t)&io) != IpcWouldBlock)
        goto failed;
    uapi_word_t ready;
    if(!channel_control(uapi, 3, 0, &ready))
        goto failed;
    io.flags = 0;
    if(uapi->syscall(SysIpcSend, handle, (uintptr_t)&io) != IpcOk)
        goto failed;
    io.message.value = IPC_QUEUE_DEPTH + 1;
    if(uapi->syscall(SysIpcSend, handle, (uintptr_t)&io) != IpcOk ||
       uapi->syscall(SysIpcRecv, handle, (uintptr_t)&io) != IpcOk ||
       io.message.value != 99 ||
       uapi->syscall(SysIpcRecv, handle, (uintptr_t)&io) != IpcPeerClosed)
        goto failed;
    if(uapi->syscall(SysIpcSend, handle, (uintptr_t)&io) != IpcPeerClosed ||
       uapi->syscall(SysIpcClose, handle, 0) != IpcOk ||
       uapi->syscall(SysIpcRecv, handle, (uintptr_t)&io) != IpcInvalidEndpoint)
        goto failed;
    if(uapi->syscall(SysIpcCreate, (uintptr_t)&request, 0) != IpcOk ||
       request.handle == handle ||
       uapi->syscall(SysIpcClose, request.handle, 0) != IpcOk)
        goto failed;
    uapi->log(Info, msg_channel_creator);
    return;
failed:
    uapi->log(Error, msg_channel_error);
}

static void SECTION(SECT_USER_CODE) user_channel_peer(uapi_desc_t const* uapi) {
    if(!channel_wait(uapi, 4, 0))
        goto failed;
    ipc_open_t request;
    channel_request(&request);
    if(uapi->syscall(SysIpcOpen, (uintptr_t)&request, 0) != IpcOk)
        goto failed;
    uintptr_t handle = request.handle;
    if(uapi->syscall(SysIpcOpen, (uintptr_t)&request, 0) != IpcBusy)
        goto failed;
    ipc_io_t io;
    io.flags = 0;
    for(size_t i = 0; i < IPC_QUEUE_DEPTH + 2; ++i)
        if(uapi->syscall(SysIpcRecv, handle, (uintptr_t)&io) != IpcOk ||
           io.message.value != i || io.message.method != 17 ||
           io.message.length != 1 || io.message.data[0] != 0x5a)
            goto failed;
    io.message.value = 99;
    if(uapi->syscall(SysIpcSend, handle, (uintptr_t)&io) != IpcOk)
        goto failed;
    /* Process teardown, not an explicit close, must wake the blocked peer. */
    uapi->log(Info, msg_channel_peer);
    return;
failed:
    uapi->log(Error, msg_channel_error);
}

static void SECTION(SECT_USER_CODE) user_channel_cancelled(uapi_desc_t const* uapi) {
    /* Force the peer's first open to precede creation. */
    if(!channel_wait(uapi, 4, 0))
        goto failed;
    ipc_open_t request;
    channel_request(&request);
    if(uapi->syscall(SysIpcCreate, (uintptr_t)&request, 0) != IpcOk)
        goto failed;
    uintptr_t handle = request.handle;
    ipc_io_t io;
    io.flags = 0;
    io.message.version = IPC_MESSAGE_VERSION;
    io.message.method = 1;
    io.message.length = 0;
    io.message.value = handle;
    if(uapi->syscall(SysIpcSend, handle, (uintptr_t)&io) != IpcOk ||
       uapi->syscall(SysIpcRecv, handle, (uintptr_t)&io) != IpcCancelled ||
       uapi->syscall(SysIpcClose, handle, 0) != IpcInvalidEndpoint)
        goto failed;
    uapi->log(Info, msg_channel_cancelled);
    return;
failed:
    uapi->log(Error, msg_channel_error);
}

static void SECTION(SECT_USER_CODE) user_channel_canceller(uapi_desc_t const* uapi) {
    ipc_open_t request;
    channel_request(&request);
    if(uapi->syscall(SysIpcOpen, (uintptr_t)&request, 0) != IpcNotFound)
        goto failed;
    uapi_word_t ready;
    if(!channel_control(uapi, 3, 0, &ready))
        goto failed;
    uapi_word_t status;
    do {
        status = uapi->syscall(SysIpcOpen, (uintptr_t)&request, 0);
        if(status == IpcNotFound)
            uapi->syscall(SysYield, 0, 0);
    } while(status == IpcNotFound);
    if(status != IpcOk)
        goto failed;
    ipc_io_t io;
    io.flags = 0;
    /* Close only after the creator has registered its blocking receive. */
    if(uapi->syscall(SysIpcRecv, request.handle, (uintptr_t)&io) != IpcOk ||
       !channel_wait(uapi, 9, io.message.value) ||
       uapi->syscall(SysIpcClose, io.message.value, 0) != IpcOk ||
       uapi->syscall(SysIpcClose, request.handle, 0) != IpcOk)
        goto failed;
    return;
failed:
    uapi->log(Error, msg_channel_error);
}

static void SECTION(SECT_USER_CODE) user_basic(uapi_desc_t const* uapi) {
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = IpcTimeUptime;
    message.length = 0;
    message.value = 0;
    if(uapi->syscall(SysIpcCall, TEST_ENDPOINT, (uintptr_t)&message) != IpcOk ||
       message.value != TEST_ENDPOINT ||
       uapi->syscall(SysIpcCall, 99, (uintptr_t)&message) != IpcInvalidEndpoint ||
       uapi->syscall(SysIpcCall, IpcEndpointTime, (uintptr_t)&message) != IpcOk)
        uapi->log(Error, msg_pointer);
    message.version = 0;
    if(uapi->syscall(SysIpcCall, IpcEndpointTime, (uintptr_t)&message) != IpcInvalidMessage)
        uapi->log(Error, msg_pointer);
    message.version = IPC_MESSAGE_VERSION;
    message.length = IPC_INLINE_MAX + 1;
    if(uapi->syscall(SysIpcCall, IpcEndpointTime, (uintptr_t)&message) != IpcTooLarge)
        uapi->log(Error, msg_pointer);
    message.length = 0;
    message.method = 99;
    if(uapi->syscall(SysIpcCall, IpcEndpointTime, (uintptr_t)&message) != IpcUnsupported)
        uapi->log(Error, msg_pointer);
    message.method = IpcLogWrite;
    message.value = Trace + 1;
    if(uapi->syscall(SysIpcCall, IpcEndpointLog, (uintptr_t)&message) != IpcInvalidMessage)
        uapi->log(Error, msg_pointer);
    message.value = Info;
    message.length = 1;
    message.data[0] = 0;
    if(uapi->syscall(SysIpcCall, IpcEndpointLog, (uintptr_t)&message) != IpcInvalidMessage)
        uapi->log(Error, msg_pointer);
    char large[IPC_INLINE_MAX + 2];
    volatile char* large_bytes = large;
    for(size_t i = 0; i < sizeof(large) - 1; ++i)
        large_bytes[i] = 'x';
    large_bytes[IPC_INLINE_MAX - 1] = '\n';
    large_bytes[IPC_INLINE_MAX] = 0;
    if(uapi->log(Trace, large) != IpcOk)
        uapi->log(Error, msg_pointer);
    large_bytes[IPC_INLINE_MAX] = 'x';
    large_bytes[sizeof(large) - 1] = 0;
    if(uapi->log(Trace, large) != IpcTooLarge)
        uapi->log(Error, msg_pointer);
    uapi->log(Info, msg_syscall);
    uapi->log(Info, msg_format);
    uapi->syscall(SysThrExit, 0, 0);
    uapi->log(Error, msg_exit);
}

static void SECTION(SECT_USER_CODE) user_busy(uapi_desc_t const* uapi) {
    for(volatile unsigned long i = 0; i < 10000000; ++i)
        asm volatile("pause");
    uapi->log(Info, msg_busy);
}

static void SECTION(SECT_USER_CODE) user_null(uapi_desc_t const* uapi) {
    volatile uint8_t* volatile null_ptr = (volatile uint8_t*)0x10;
    *null_ptr = 1;
    uapi->log(Error, msg_null);
}

static void SECTION(SECT_USER_CODE) user_kernel_read(uapi_desc_t const* uapi) {
    volatile uint8_t value = *(volatile uint8_t*)(uintptr_t)&boottest_start;
    uapi->log(Error, msg_kernel);
    (void)value;
}

static void SECTION(SECT_USER_CODE) user_bad_syscall(uapi_desc_t const* uapi) {
    uapi->syscall((syscall_t)99, 0, 0);
    uapi->log(Info, msg_syscall);
    uapi->syscall(SysThrExit, 0, 0);
}

static void SECTION(SECT_USER_CODE) user_bad_pointer(uapi_desc_t const* uapi) {
    uapi->syscall(SysIpcCall, IpcEndpointLog, 0xdead0000);
    uapi->log(Error, msg_pointer);
}

static void SECTION(SECT_USER_CODE) user_kernel_pointer(uapi_desc_t const* uapi) {
    uapi->syscall(SysIpcCall, IpcEndpointLog, (uintptr_t)&boottest_start);
    uapi->log(Error, msg_pointer);
}

static void SECTION(SECT_USER_CODE) user_readonly_ipc(uapi_desc_t const* uapi) {
    uapi->syscall(SysIpcCall, IpcEndpointTime, (uintptr_t)msg_syscall);
    uapi->log(Error, msg_pointer);
}

static void SECTION(SECT_USER_CODE) user_ipc_payload(uapi_desc_t const* uapi) {
    ipc_message_t* message = (ipc_message_t*)(SHEAP_END - __builtin_offsetof(ipc_message_t, data));
    message->version = IPC_MESSAGE_VERSION;
    message->method = IpcLogWrite;
    message->length = 1;
    message->value = Info;
    uapi->syscall(SysIpcCall, IpcEndpointLog, (uintptr_t)message);
    uapi->log(Error, msg_pointer);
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

static void kernel_lock_schedule(uapi_desc_t const* uapi) {
    spinlock_t lock;
    spl_init(&lock);
    boottest_start_marker();
    spl_lock(&lock);
    uapi->syscall(SysYield, 0, 0);
    fatal("boot test: scheduled with a spinlock\n");
}

static void kernel_scope_schedule(uapi_desc_t const* uapi) {
    boottest_start_marker();
    INTR_KERNEL_GUARD;
    uapi->syscall(SysSchedule, 0, 0);
}

static void kernel_lock_scope(uapi_desc_t const* uapi) {
    boottest_start_marker();
    spinlock_t lock;
    spl_init(&lock);
    spl_lock(&lock);
    if(!kheap_alloc(32))
        fatal("boot test: allocation unexpectedly failed\n");
    fatal("boot test: inverted lock order was accepted\n");
}

static void boottest_start_marker(void) {
    info("TACHYON_TEST_FAULT_BEGIN\n");
}

/* expected final state of the user thread for the user scenarios, or -1 if
 * the scenario ends by aborting the guest. */
static int expected_user_state(void) {
    switch(scenario) {
    case ScenarioBasic:
    case ScenarioSmp:
    case ScenarioSmpShared:
    case ScenarioKernelSmp:
    case ScenarioTlb:
    case ScenarioKernelParallel:
    case ScenarioRemoteThread:
    case ScenarioChannel:
    case ScenarioChannelCancel:
    case ScenarioUserBadSyscall:
    case ScenarioReapWait:
    case ScenarioReapBusy:
    case ScenarioReapRepeat:
        return Exited;
    case ScenarioUserNull:
    case ScenarioUserKernelRead:
    case ScenarioUserBadPointer:
    case ScenarioUserKernelPointer:
    case ScenarioUserReadOnlyIpc:
    case ScenarioUserIpcPayload:
    case ScenarioReapFaultWait:
        return Aborting;
    default:
        return -1;
    }
}

void boottest_thread_reaped(thread_t const* thread) {
    pid_t pid = thread->parent->id;
    thread_state_t state = thread->state;
    if((scenario == ScenarioSmp || scenario == ScenarioSmpShared) && pid != core->id) {
        for(size_t i = 0; i < smp_processes; ++i) {
            if(smp_pids[i] == pid) {
                if(state != Exited)
                    fatal("boot test: SMP user thread aborted\n");
                smp_process_ptrs[i] = NULL;
                ++smp_reaped;
                return;
            }
        }
        fatal("boot test: unexpected SMP process\n");
    }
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
        sched_unblock(waiting_thread);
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
    size_t stopped = 0;
    for(size_t i = 0; i < cpu_discovered_count(); ++i) {
        uint32_t id;
        if(cpu_discovered_id(i, &id) && id != cpu_current_id() &&
           __atomic_load_n(&cpu_locals(id)->stopped, __ATOMIC_ACQUIRE)) {
            if(__atomic_load_n(&cpu_locals(id)->tlb_ready, __ATOMIC_ACQUIRE))
                fatal("boot test: stopped AP retains TLB participation\n");
            ++stopped;
        }
    }
    if(stopped != smp_parked_count())
        fatal("boot test: AP shutdown incomplete\n");
    info("TACHYON_TEST_AP_SHUTDOWN\n");
    if(scenario == ScenarioTlb) {
        if(!tlb_reader_done)
            fatal("boot test: remote TLB invalidation incomplete\n");
        info("TACHYON_TEST_REMOTE_TLB\n");
    }
    if(scenario == ScenarioSmp || scenario == ScenarioSmpShared) {
        if(prc_user_count() || smp_reaped != smp_processes ||
           smp_seen_count != smp_parked_count() || !smp_parallel ||
           (smp_shared && !smp_shared_parallel))
            fatal("boot test: AP user execution or cleanup incomplete\n");
        info("TACHYON_TEST_SMP_THREADS\n");
        if(smp_shared)
            info("TACHYON_TEST_SHARED_THREADS\n");
        info("TACHYON_TEST_PASS\n");
        outl(0x10, 0xf4);
        for(;;)
            asm volatile("cli; hlt");
    }
    bool waiting_scenario = scenario == ScenarioReapWait || scenario == ScenarioReapFaultWait;
    size_t expected_threads = waiting_scenario || scenario == ScenarioChannelCancel ? 2 : 1;
    if(prc_user_count() != 0 || user_reaped != expected_threads ||
       bundle_reaped != (scenario == ScenarioBasic || scenario == ScenarioChannel ? 1 :
                         scenario == ScenarioReapRepeat ? 4 : 0) ||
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
        { "smp", ScenarioSmp },
        { "smp-shared", ScenarioSmpShared },
        { "kernel-smp", ScenarioKernelSmp },
        { "kernel-lock-schedule", ScenarioKernelLockSchedule },
        { "kernel-lock-scope", ScenarioKernelLockScope },
        { "tlb", ScenarioTlb },
        { "kernel-parallel", ScenarioKernelParallel },
        { "kernel-scope-schedule", ScenarioKernelScopeSchedule },
        { "remote-thread", ScenarioRemoteThread },
        { "channel", ScenarioChannel },
        { "channel-cancel", ScenarioChannelCancel },
        { "user-null", ScenarioUserNull },
        { "user-kernel-read", ScenarioUserKernelRead },
        { "user-bad-syscall", ScenarioUserBadSyscall },
        { "user-bad-pointer", ScenarioUserBadPointer },
        { "user-kernel-pointer", ScenarioUserKernelPointer },
        { "user-readonly-ipc", ScenarioUserReadOnlyIpc },
        { "user-ipc-payload", ScenarioUserIpcPayload },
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
    boottest_cpu_locals();
    for(char const** argument = cmd_get(); *argument; ++argument) {
        if(strcmp(*argument, "-rtc-test-delay") == 0) {
            systime_stall(1500000);
            uint64_t start = tsc_read();
            uint64_t before = systime();
            for(size_t i = 0; i < 10; ++i) {
                systime_stall(i & 1 ? 120000 : 130000);
                intr_enable(true);
                systime_stall(1000);
                intr_disable();
            }
            uint64_t after = systime();
            uint64_t elapsed = time_cycles_us(tsc_read() - start, tsc_hz());
            if(after < before || after - before > elapsed + 2000 ||
               elapsed > after - before + 2000)
                fatal("boot test: RTC interrupt jitter changed TSC uptime\n");
            info("TACHYON_TEST_RTC_DELAY\n");
        }
    }
    scenario = select_scenario();

    if(scenario == ScenarioKernelSmp || scenario == ScenarioTlb ||
       scenario == ScenarioKernelParallel || scenario == ScenarioRemoteThread) {
        kernel_smp_bsp = cpu_current_id();
        bool found = false;
        for(size_t i = 0; i < cpu_discovered_count(); ++i) {
            uint32_t id;
            if(cpu_discovered_id(i, &id) && id != kernel_smp_bsp && cpu_locals(id)->online) {
                kernel_smp_ap = id;
                found = true;
                break;
            }
        }
        if(!found)
            fatal("boot test: no AP for kernel migration\n");
        process_t* process = prc_new(spc_new(), PrioNormal);
        boottest_grant(process);
        thread_t* user = process ? thr_create(process,
            scenario == ScenarioTlb ? user_tlb_reader :
            scenario == ScenarioRemoteThread ? user_remote_thread : user_kernel_smp_wait,
            IsolationUser) : NULL;
        thread_t* worker = thr_create(core,
            scenario == ScenarioTlb ? kernel_tlb_writer :
            scenario == ScenarioKernelParallel ? kernel_parallel_worker :
            scenario == ScenarioRemoteThread ? kernel_remote_thread : kernel_smp_thread,
            IsolationKernel);
        if(!user || !worker)
            fatal("boot test: cannot create kernel migration threads\n");
        user_pid = process->id;
        worker->test_pinned = true;
        worker->test_cpu = scenario == ScenarioTlb ? kernel_smp_bsp : kernel_smp_ap;
        if(scenario == ScenarioRemoteThread) {
            remote_thread = user;
            worker->test_cpu = kernel_smp_bsp;
            user->test_pinned = true;
            user->test_cpu = kernel_smp_ap;
            remote_page = pmem_alloc(PAGE_SIZE_4K, PAGE_SIZE_4K);
            if(!remote_page)
                fatal("boot test: cannot allocate remote heartbeat page\n");
            void* mapped = vmem_mgmt_map(remote_page);
            memset(mapped, 0, PAGE_SIZE_4K);
            vmem_mgmt_unmap(mapped);
            if(!vmem_map(process->space, remote_page, (void*)0x400000, PG_USER | PG_WRITABLE))
                fatal("boot test: cannot map remote heartbeat page\n");
        }
        if(scenario == ScenarioKernelParallel) {
            if(!log_add_writer(kernel_parallel_log, "parallel-test"))
                fatal("boot test: cannot register parallel log observer\n");
            log_set_level("parallel-test", Info);
            thread_t* other = thr_create(core, kernel_parallel_worker, IsolationKernel);
            if(!other)
                fatal("boot test: cannot create second parallel worker\n");
            other->test_pinned = true;
            other->test_cpu = kernel_smp_bsp;
            sched_add(other);
        }
        if(scenario == ScenarioTlb) {
            tlb_process = process;
            tlb_old_page = pmem_alloc(PAGE_SIZE_4K, PAGE_SIZE_4K);
            tlb_new_page = pmem_alloc(PAGE_SIZE_4K, PAGE_SIZE_4K);
            if(!tlb_old_page || !tlb_new_page)
                fatal("boot test: cannot allocate TLB pages\n");
            uintptr_t* mapped = vmem_mgmt_map(tlb_old_page);
            *mapped = 0x11;
            vmem_mgmt_unmap(mapped);
            mapped = vmem_mgmt_map(tlb_new_page);
            *mapped = 0x22;
            vmem_mgmt_unmap(mapped);
            if(!vmem_map(process->space, tlb_old_page, (void*)0x400000, PG_USER | PG_WRITABLE))
                fatal("boot test: cannot map TLB page\n");
            user->test_pinned = true;
            user->test_cpu = kernel_smp_ap;
        }
        sched_add(user);
        sched_add(worker);
        return;
    }

    if(scenario == ScenarioSmp || scenario == ScenarioSmpShared) {
        smp_shared = scenario == ScenarioSmpShared;
        size_t count = cpu_discovered_count();
        if(count < 2 || smp_parked_count() != count - 1 ||
           count > (size_t)-1 / (2 * sizeof(*smp_pids)) ||
           count > (size_t)-1 / (2 * sizeof(*smp_process_ptrs)))
            fatal("boot test: APs unavailable for scheduling\n");
        smp_processes = count * 2;
        smp_seen = kheap_alloc(count * sizeof(*smp_seen));
        smp_pids = kheap_alloc(smp_processes * sizeof(*smp_pids));
        smp_process_ptrs = kheap_alloc(smp_processes * sizeof(*smp_process_ptrs));
        if(!smp_seen || !smp_pids || !smp_process_ptrs)
            fatal("boot test: cannot allocate SMP tracking\n");
        memset(smp_seen, 0, count * sizeof(*smp_seen));
        process_t* shared = smp_shared ? prc_new(spc_new(), PrioNormal) : NULL;
        if(smp_shared && !shared)
            fatal("boot test: cannot create shared process\n");
        for(size_t i = 0; i < smp_processes; ++i) {
            process_t* process = smp_shared ? shared : prc_new(spc_new(), PrioNormal);
            boottest_grant(process);
            thread_t* thread = process ? thr_create(process, user_smp, IsolationUser) : NULL;
            if(!thread)
                fatal("boot test: cannot create SMP user thread\n");
            smp_pids[i] = process->id;
            smp_process_ptrs[i] = process;
            sched_add(thread);
        }
        return;
    }

    if(scenario == ScenarioChannel) {
        process_t* creator = prc_new(spc_new(), PrioHighest);
        process_t* peer = prc_new(spc_new(), PrioNormal);
        boottest_grant(creator);
        boottest_grant(peer);
        thread_t* first = creator ? thr_create(creator, user_channel_creator, IsolationUser) : NULL;
        thread_t* second = peer ? thr_create(peer, user_channel_peer, IsolationUser) : NULL;
        if(!first || !second)
            fatal("boot test: cannot create channel peers\n");
        user_pid = creator->id;
        bundle_pid = peer->id;
        sched_add(first);
        sched_add(second);
        return;
    }
    if(scenario == ScenarioChannelCancel) {
        process_t* process = prc_new(spc_new(), PrioNormal);
        boottest_grant(process);
        thread_t* first = process ? thr_create(process, user_channel_cancelled, IsolationUser) : NULL;
        thread_t* second = process ? thr_create(process, user_channel_canceller, IsolationUser) : NULL;
        if(!first || !second)
            fatal("boot test: cannot create cancellation threads\n");
        user_pid = process->id;
        sched_add(first);
        sched_add(second);
        return;
    }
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
        for(uintptr_t page = (uintptr_t)&_core_vma_user_code;
            page < (uintptr_t)&_core_vma_user_ecode; page += 0x1000)
            if(!vmem_user_readable(bundle_thread->parent->space, page))
                fatal("boot test: UAPI code page missing from application\n");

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
    case ScenarioSmp:               break;
    case ScenarioSmpShared:         break;
    case ScenarioKernelSmp:         break;
    case ScenarioKernelLockSchedule: kernel_entry = kernel_lock_schedule; break;
    case ScenarioKernelLockScope:    kernel_entry = kernel_lock_scope; break;
    case ScenarioTlb:               break;
    case ScenarioKernelParallel:    break;
    case ScenarioRemoteThread:      break;
    case ScenarioKernelScopeSchedule: kernel_entry = kernel_scope_schedule; break;
    case ScenarioChannel:           break;
    case ScenarioChannelCancel:     break;
    case ScenarioUserNull:          user_entry = (thread_start_t)user_null; break;
    case ScenarioUserKernelRead:    user_entry = (thread_start_t)user_kernel_read; break;
    case ScenarioUserBadSyscall:    user_entry = (thread_start_t)user_bad_syscall; break;
    case ScenarioUserBadPointer:    user_entry = (thread_start_t)user_bad_pointer; break;
    case ScenarioUserKernelPointer: user_entry = (thread_start_t)user_kernel_pointer; break;
    case ScenarioUserReadOnlyIpc:   user_entry = (thread_start_t)user_readonly_ipc; break;
    case ScenarioUserIpcPayload:    user_entry = (thread_start_t)user_ipc_payload; break;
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
        boottest_grant(uproc);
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
            boottest_grant(busy_process);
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
