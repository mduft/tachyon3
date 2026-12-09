/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "smp.h"
#include "smp_low.h"
#include "cpu.h"
#include "intr.h"
#include "kheap.h"
#include "lapic.h"
#include "log.h"
#include "mem.h"
#include "msr.h"
#include "pmem.h"
#include "rm.h"
#include "tsc.h"
#include "dyngdt.h"
#include "gdt.h"
#include "tss.h"
#include "tlb.h"
#ifdef TACHYON_TEST_BOOT
#include "cmd.h"
#include "string.h"
#endif

#define AP_WAIT_LOOPS 10000000u
#define AP_ICR_PENDING (1u << 12)
#define AP_ICR_LEVEL (1u << 15)
#define AP_ICR_ASSERT (1u << 14)

enum { ApWaiting, ApParked, ApCancelled, ApSchedule };

typedef struct smp_ap {
    uint32_t id;
    unsigned int state;
    void* gdt;
    tss_t tss;
    stack_t* ist[3];
    stack_t* bootstrap;
    struct smp_ap* next;
#ifdef TACHYON_TEST_BOOT
    bool test_timeout;
    bool test_late;
#endif
} smp_ap_t;

extern char smp_boot_start[], smp_boot_end[], smp_boot_gdt[], smp_boot_gdtr[];
extern char smp_boot_protected[], smp_boot_far32[], smp_boot_long[], smp_boot_far64[];
extern char smp_boot_cr3[], smp_boot_stack[], smp_boot_entry[], smp_boot_argument[];
extern char x86_64_pg_pml4[];
extern void x86_64_idt_load(void);

static size_t parked_count;
static smp_ap_t* started_aps;
#ifdef TACHYON_TEST_BOOT
static bool test_timeout_next;
#endif

static size_t boot_offset(char const* symbol) {
    return (uintptr_t)symbol - (uintptr_t)smp_boot_start;
}

static void boot_write(void* page, char const* symbol, void const* value, size_t length) {
    memcpy((uint8_t*)page + boot_offset(symbol), value, length);
}

static bool smp_delay(uint64_t microseconds) {
    uint64_t ticks_per_us = tsc_hz() / 1000000;
    if(!ticks_per_us || microseconds > (uint64_t)-1 / ticks_per_us)
        return false;
    uint64_t start = tsc_read();
    uint64_t ticks = microseconds * ticks_per_us;
    for(size_t i = 0; i < AP_WAIT_LOOPS; ++i) {
        if(tsc_read() - start >= ticks)
            return true;
        asm volatile("pause");
    }
    return false;
}

static bool smp_icr_ready(void) {
    for(size_t i = 0; i < AP_WAIT_LOOPS; ++i) {
        if(!(APIC_REG(APIC_REG_ICR0) & AP_ICR_PENDING))
            return true;
        asm volatile("pause");
    }
    return false;
}

static bool smp_send(uint32_t id, uint32_t command) {
    if(!smp_icr_ready())
        return false;
    APIC_REG(APIC_REG_ICR1) = id << 24;
    APIC_REG(APIC_REG_ICR0) = command;
    return smp_icr_ready();
}

static void smp_ap_entry(smp_ap_t* ap) {
    unsigned int expected = ApWaiting;
    if(lapic_cpuid() == ap->id) {
        dyngdt_activate(ap->gdt);
        x86_64_idt_load();
        thr_ctx_cpu_init();
        lapic_init_local();
#ifdef TACHYON_TEST_BOOT
        if(ap->test_timeout)
            while(__atomic_load_n(&ap->state, __ATOMIC_ACQUIRE) == ApWaiting)
                asm volatile("pause");
#endif
        __atomic_compare_exchange_n(&ap->state, &expected, ApParked, false,
                                    __ATOMIC_RELEASE, __ATOMIC_RELAXED);
#ifdef TACHYON_TEST_BOOT
        if(ap->test_timeout && expected == ApCancelled)
            __atomic_store_n(&ap->test_late, true, __ATOMIC_RELEASE);
#endif
    }
    while(__atomic_load_n(&ap->state, __ATOMIC_ACQUIRE) != ApSchedule)
        asm volatile("pause" ::: "memory");
    if(!lapic_timer_start_ap())
        fatal("cannot start AP scheduler timer\n");
    tlb_enable_cpu();
    asm volatile("sti");
    for(;;)
        asm volatile("hlt");
}

static void smp_free_ap(smp_ap_t* ap) {
    if(!ap)
        return;
    for(size_t i = 0; i < 3; ++i)
        if(ap->ist[i])
            stka_free(kstack_allocator, ap->ist[i]);
    if(ap->bootstrap)
        stka_free(kstack_allocator, ap->bootstrap);
    if(ap->gdt)
        kheap_free(ap->gdt);
    kheap_free(ap);
}

static smp_ap_t* smp_prepare_ap(uint32_t id) {
    smp_ap_t* ap = kheap_alloc(sizeof(*ap));
    if(!ap)
        return NULL;
    memset(ap, 0, sizeof(*ap));
    ap->id = id;
    ap->state = ApWaiting;
    ap->gdt = kheap_alloc(GDT_VSZ);
    if(!ap->gdt)
        goto fail;
    memset(ap->gdt, 0, GDT_VSZ);
    for(size_t i = 0; i < 3; ++i) {
        ap->ist[i] = stka_alloc(kstack_allocator);
        if(!ap->ist[i])
            goto fail;
        ap->tss.ist[i + 1] = ap->ist[i]->top;
    }
    ap->bootstrap = stka_alloc(kstack_allocator);
    if(!ap->bootstrap)
        goto fail;
    ap->tss.iobm_off = sizeof(ap->tss);
    dyngdt_write(ap->gdt, GDT_KCODE64, 0, 0xffffffff, GDT_TYPE_CODE | GDT_TYPE_CODE_READ_ENABLE, RING_KERNEL, true, false);
    dyngdt_write(ap->gdt, GDT_KDATA64, 0, 0xffffffff, GDT_TYPE_DATA_WRITE_ENABLE, RING_KERNEL, true, false);
    dyngdt_write(ap->gdt, GDT_UCODE64, 0, 0xffffffff, GDT_TYPE_CODE | GDT_TYPE_CODE_READ_ENABLE, RING_USERSPACE, true, false);
    dyngdt_write(ap->gdt, GDT_UDATA64, 0, 0xffffffff, GDT_TYPE_DATA_WRITE_ENABLE, RING_USERSPACE, true, false);
    dyngdt_write(ap->gdt, GDT_KTSS, (uintptr_t)&ap->tss, sizeof(ap->tss) - 1, GDT_TYPE_TSS, RING_USERSPACE, false, true);
    return ap;
fail:
    smp_free_ap(ap);
    return NULL;
}

static bool smp_wait_for_ap(smp_ap_t* ap) {
    uint64_t ticks = tsc_hz() / 2;
    uint64_t start = tsc_read();
    for(size_t i = 0; i < AP_WAIT_LOOPS; ++i) {
        if(__atomic_load_n(&ap->state, __ATOMIC_ACQUIRE) == ApParked)
            return true;
        if(tsc_read() - start >= ticks)
            break;
        asm volatile("pause");
    }
    unsigned int expected = ApWaiting;
    if(!__atomic_compare_exchange_n(&ap->state, &expected, ApCancelled, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return expected == ApParked;
    return false;
}

static bool smp_start_one(acpi_read_t read, void* context, uint32_t id) {
    if(id > 255) {
        warn("cannot start x2APIC CPU %d in xAPIC mode\n", id);
        return false;
    }
    smp_ap_t* ap = smp_prepare_ap(id);
    if(!ap) {
        warn("cannot allocate AP startup context\n");
        return false;
    }
#ifdef TACHYON_TEST_BOOT
    ap->test_timeout = test_timeout_next;
    test_timeout_next = false;
#endif
    phys_addr_t page = 0, start = 0;
    while(smp_low_find(read, context, boot_state.bx, start, &page)) {
        if(pmem_claim_conventional(page))
            break;
        start = page + PMEM_PAGESIZE;
        page = 0;
    }
    if(!page) {
        smp_free_ap(ap);
        warn("no safely owned low-memory page for AP startup\n");
        return false;
    }
    rm_protect_conventional();
    void* destination = (void*)(RM_VIRTUAL + page);
    size_t size = (uintptr_t)smp_boot_end - (uintptr_t)smp_boot_start;
    if(size > PMEM_PAGESIZE || (uintptr_t)x86_64_pg_pml4 > 0xffffffffu)
        fatal("invalid AP startup image or page table\n");
    memcpy(destination, smp_boot_start, size);
    uint32_t gdt = page + boot_offset(smp_boot_gdt);
    uint32_t far32 = page + boot_offset(smp_boot_protected);
    uint32_t far64 = page + boot_offset(smp_boot_long);
    uint32_t cr3 = (uintptr_t)x86_64_pg_pml4;
    uintptr_t top = ap->bootstrap->top;
    uintptr_t entry = (uintptr_t)smp_ap_entry;
    uintptr_t argument = (uintptr_t)ap;
    memcpy((uint8_t*)destination + boot_offset(smp_boot_gdtr) + 2, &gdt, sizeof(gdt));
    boot_write(destination, smp_boot_far32, &far32, sizeof(far32));
    boot_write(destination, smp_boot_far64, &far64, sizeof(far64));
    boot_write(destination, smp_boot_cr3, &cr3, sizeof(cr3));
    boot_write(destination, smp_boot_stack, &top, sizeof(top));
    boot_write(destination, smp_boot_entry, &entry, sizeof(entry));
    boot_write(destination, smp_boot_argument, &argument, sizeof(argument));
    __atomic_thread_fence(__ATOMIC_SEQ_CST);

    uint32_t init = (APIC_DM_INIT << 8) | AP_ICR_LEVEL;
    uint32_t sipi = (6u << 8) | (page / PMEM_PAGESIZE);
    if(!smp_send(id, init | AP_ICR_ASSERT) || !smp_delay(10000) ||
       !smp_send(id, init) || !smp_delay(200) ||
       !smp_send(id, sipi) || !smp_delay(200) || !smp_send(id, sipi) ||
       !smp_wait_for_ap(ap)) {
        unsigned int expected = ApWaiting;
        __atomic_compare_exchange_n(&ap->state, &expected, ApCancelled, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
#ifdef TACHYON_TEST_BOOT
        if(ap->test_timeout) {
            for(size_t i = 0; i < AP_WAIT_LOOPS; ++i) {
                if(__atomic_load_n(&ap->test_late, __ATOMIC_ACQUIRE)) {
                    info("TACHYON_TEST_LATE_AP_REJECTED\n");
                    break;
                }
                asm volatile("pause");
            }
        }
#endif
        warn("AP %d did not start\n", id);
        return false;
    }
    ap->next = started_aps;
    started_aps = ap;
    cpu_locals(id)->online = true;
    return true;
}

void smp_start(acpi_read_t read, void* context) {
    if(intr_state())
        fatal("AP startup requires interrupts disabled\n");
    if(boot_state.ax != 0x2badb002 || !read || !tsc_hz() ||
       (msr_read(IA32_APIC_BASE) & (1u << 10))) {
        warn("AP startup requires Multiboot, calibrated TSC and xAPIC mode\n");
        return;
    }
    uint32_t flags;
    if(read(context, boot_state.bx, &flags, sizeof(flags)))
        debug("AP startup Multiboot flags: 0x%x\n", flags);
#ifdef TACHYON_TEST_BOOT
    for(char const** argument = cmd_get(); *argument; ++argument)
        if(strcmp(*argument, "-smp-test-timeout") == 0)
            test_timeout_next = true;
#endif
    for(size_t i = 0; i < cpu_discovered_count(); ++i) {
        uint32_t id;
        if(cpu_discovered_id(i, &id) && id != cpu_current_id() &&
           smp_start_one(read, context, id))
            ++parked_count;
    }
    info("APs parked: %d\n", parked_count);
}

size_t smp_parked_count(void) {
    return parked_count;
}

void smp_schedule_aps(void) {
    if(!parked_count)
        return;
    intr_smp_enable();
    tlb_enable_cpu();
    for(smp_ap_t* ap = started_aps; ap; ap = ap->next)
        __atomic_store_n(&ap->state, ApSchedule, __ATOMIC_RELEASE);
}

static bool smp_stop_handler(interrupt_t* state) {
    cpu_locals_t* local = cpu_locals(cpu_current_id());
    lapic_eoi();
    if(!__atomic_load_n(&local->stop_requested, __ATOMIC_ACQUIRE))
        fatal("CPU stop interrupt without shutdown request\n");
    __atomic_store_n(&local->tlb_ready, false, __ATOMIC_RELEASE);
    intr_smp_release();
    __atomic_store_n(&local->stopped, true, __ATOMIC_RELEASE);
    for(;;)
        asm volatile("cli; hlt" ::: "memory");
}

void smp_halt_aps(void) {
    if(!parked_count)
        return;
    if(intr_state() || !lapic_is_bsp() || thr_ctx_get()->spinlocks ||
       thr_ctx_get()->kernel_scopes)
        fatal("invalid CPU shutdown context\n");
    intr_add(IRQ_CPU_STOP, smp_stop_handler);
    intr_smp_release();
    for(smp_ap_t* ap = started_aps; ap; ap = ap->next) {
        cpu_locals_t* local = cpu_locals(ap->id);
        __atomic_store_n(&local->stop_requested, true, __ATOMIC_RELEASE);
        if(!lapic_send_ipi(ap->id, IRQ_CPU_STOP))
            fatal("cannot stop AP %u\n", ap->id);
    }
    uint64_t start = tsc_read();
    for(smp_ap_t* ap = started_aps; ap; ap = ap->next) {
        cpu_locals_t* local = cpu_locals(ap->id);
        while(!__atomic_load_n(&local->stopped, __ATOMIC_ACQUIRE)) {
            tlb_poll();
            if(tsc_read() - start > tsc_hz() * 5)
                fatal("AP %u did not stop\n", ap->id);
            asm volatile("pause");
        }
    }
    intr_smp_enter();
    info("APs stopped: %lu\n", parked_count);
}
