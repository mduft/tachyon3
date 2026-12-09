/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "tlb.h"
#include "cpu.h"
#include "intr.h"
#include "lapic.h"
#include "log.h"
#include "tsc.h"

static uint64_t generation;

static void tlb_flush(void) {
    uintptr_t cr4;
    asm volatile("mov %%cr4, %0" : "=r"(cr4));
    if(cr4 & (1u << 7)) {
        uintptr_t without = cr4 & ~(uintptr_t)(1u << 7);
        asm volatile("mov %0, %%cr4; mov %1, %%cr4"
                     :: "r"(without), "r"(cr4) : "memory");
    } else {
        uintptr_t cr3;
        asm volatile("mov %%cr3, %0; mov %0, %%cr3" : "=r"(cr3) :: "memory");
    }
}

void tlb_enable_cpu(void) {
    cpu_locals_t* local = cpu_locals(cpu_current_id());
    tlb_flush();
    __atomic_store_n(&local->tlb_ready, true, __ATOMIC_RELEASE);
}

void tlb_poll(void) {
    cpu_locals_t* local = cpu_locals(cpu_current_id());
    uint64_t requested = __atomic_load_n(&local->tlb_request, __ATOMIC_ACQUIRE);
    if(requested == __atomic_load_n(&local->tlb_ack, __ATOMIC_RELAXED))
        return;
    tlb_flush();
    __atomic_store_n(&local->tlb_ack, requested, __ATOMIC_RELEASE);
}

void tlb_interrupt(void) {
    tlb_poll();
    lapic_eoi();
}

void tlb_shootdown(void) {
    intr_disable();
    cpu_locals_t* self = cpu_locals(cpu_current_id());
    tlb_flush();
    if(!__atomic_load_n(&self->tlb_ready, __ATOMIC_ACQUIRE)) {
        intr_enable(true);
        return;
    }
    if(!self->kernel_locked || generation == (uint64_t)-1)
        fatal("invalid TLB shootdown ownership or generation\n");
    uint64_t request = ++generation;
    for(size_t i = 0; i < cpu_discovered_count(); ++i) {
        uint32_t id;
        if(!cpu_discovered_id(i, &id))
            fatal("missing CPU in TLB shootdown\n");
        cpu_locals_t* local = cpu_locals(id);
        if(local == self || !__atomic_load_n(&local->tlb_ready, __ATOMIC_ACQUIRE))
            continue;
        __atomic_store_n(&local->tlb_request, request, __ATOMIC_RELEASE);
        if(!lapic_send_ipi(id, IRQ_TLB))
            fatal("cannot send TLB invalidation to CPU %u\n", id);
    }
    uint64_t start = tsc_read();
    for(size_t i = 0; i < cpu_discovered_count(); ++i) {
        uint32_t id;
        cpu_discovered_id(i, &id);
        cpu_locals_t* local = cpu_locals(id);
        if(local == self || __atomic_load_n(&local->tlb_request, __ATOMIC_ACQUIRE) != request)
            continue;
        while(__atomic_load_n(&local->tlb_ack, __ATOMIC_ACQUIRE) != request) {
            if(tsc_read() - start > tsc_hz() * 5)
                fatal("CPU %u did not acknowledge TLB invalidation\n", id);
            asm volatile("pause");
        }
    }
    intr_enable(true);
}
