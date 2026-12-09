/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "tachyon.h"
#include "log.h"
#include "intr.h"
#include "list.h"
#include "reg.h"
#include "ldsym.h"
#include "ksym.h"
#include "mem.h"
#include "syscall.h"
#include "cpu.h"
#include "tlb.h"

/** 
 * the maximum supported interrupt gate. this is fixed
 * in <arch>/idt.S by initializing those gates.
 */
#define MAX_INTR    256

/**
 * Describes an entry in the interrupt handler tabel.
 */
typedef struct {
    gatemode_t mode;            /**< the gates trigger mode */
    union {
        intr_handler_t handler; /**< the single handler. */
        list_t* list;           /**< the list of handlers. */
    } h;
} intr_gate_desc_t;

/** only used internally for debug dump! */
typedef struct {
    uint16_t offs_lo;
    uint16_t seg_sel;
    uint16_t flags;
    uint16_t offs_m;
    uint32_t offs_hi;
    uint32_t res;
} PACKED idt_entry_t;

/**
 * Holds the desciptors of all interrupt gates.
 */
intr_gate_desc_t intr_gate_table[MAX_INTR];
static unsigned int smp_kernel_lock;
static bool smp_kernel_enabled;

void intr_smp_enable(void) {
    if(intr_state() || smp_kernel_enabled)
        fatal("invalid SMP kernel lock initialization\n");
    cpu_locals_t* local = cpu_locals(cpu_current_id());
    __atomic_store_n(&smp_kernel_lock, 1, __ATOMIC_RELAXED);
    local->kernel_locked = true;
    __atomic_store_n(&smp_kernel_enabled, true, __ATOMIC_RELEASE);
}

void intr_smp_enter(void) {
    if(!__atomic_load_n(&smp_kernel_enabled, __ATOMIC_ACQUIRE))
        return;
    cpu_locals_t* local = cpu_locals(cpu_current_id());
    if(local->kernel_locked)
        return;
#ifdef TACHYON_TEST_BOOT
    __atomic_store_n(&local->test_kernel_waiting, true, __ATOMIC_RELEASE);
#endif
    while(__atomic_exchange_n(&smp_kernel_lock, 1, __ATOMIC_ACQUIRE)) {
        while(__atomic_load_n(&smp_kernel_lock, __ATOMIC_RELAXED)) {
            tlb_poll();
            asm volatile("pause");
        }
    }
    local->kernel_locked = true;
#ifdef TACHYON_TEST_BOOT
    __atomic_store_n(&local->test_kernel_waiting, false, __ATOMIC_RELEASE);
#endif
    tlb_poll();
}

void intr_smp_leave(void) {
    if(!__atomic_load_n(&smp_kernel_enabled, __ATOMIC_ACQUIRE))
        return;
    cpu_locals_t* local = cpu_locals(cpu_current_id());
    thread_t* current = local->context->thread;
    if(current && current->serialized)
        return;
    intr_smp_release();
}

void intr_smp_release(void) {
    cpu_locals_t* local = cpu_locals(cpu_current_id());
    if(!local->kernel_locked)
        fatal("SMP kernel lock not owned on interrupt return\n");
    local->kernel_locked = false;
    __atomic_store_n(&smp_kernel_lock, 0, __ATOMIC_RELEASE);
}

bool intr_kernel_begin(void) {
    intr_disable();
    ++thr_ctx_get()->kernel_scopes;
    if(!__atomic_load_n(&smp_kernel_enabled, __ATOMIC_ACQUIRE))
        return false;
    bool acquired = !cpu_locals(cpu_current_id())->kernel_locked;
    if(acquired && thr_ctx_get()->spinlocks)
        fatal("shared-kernel scope must precede subsystem locks\n");
    intr_smp_enter();
    return acquired;
}

void intr_kernel_end(bool* acquired) {
    thr_context_t* context = thr_ctx_get();
    if(!context->kernel_scopes)
        fatal("shared-kernel scope completed without entry\n");
    --context->kernel_scopes;
    if(*acquired) {
        if(context->spinlocks || context->kernel_scopes)
            fatal("shared-kernel scope completed with locks or nested scopes held\n");
        intr_smp_release();
    }
    intr_enable(true);
}

void intr_init() {
    memset(intr_gate_table, 0, sizeof(intr_gate_table));
}

/**
 * C lowest-level iterrupt handler. All interrupts are routed here
 * from the assembly stubs/trampolines.
 *
 * @param state state information for the interrupt.
 */
void intr_dispatch(interrupt_t* state, uint16_t num) {
    if(num >= MAX_INTR)
        fatal("gate %d not available\n", num);

    intr_gate_desc_t* gate = &intr_gate_table[num];

    if(gate->mode & GateModeMultiHandler) {
        list_t* handlers = gate->h.list;
        list_node_t* node = list_begin(handlers);

        while(node) {
            intr_handler_t handler = node->data;

            if(handler && handler(state) && !(gate->mode & GateModeNotifyAll))
                return;

            node = node->next;
        }
        
    } else {
        intr_handler_t handler = gate->h.handler;

        if(handler && handler(state))
            return;
    }

    if(num == SYSC_INTERRUPT) {
        error("unhandled system call %d\n", sysc_get_call(state));
    } else {
        fatal("unhandled interrupt %d (0x%x) @ %p\n", num, state->code, state->ip);
    }
}

void intr_add(uint16_t num, intr_handler_t handler) {
    INTR_KERNEL_GUARD;
    if(num >= MAX_INTR)
        fatal("gate %d not available\n", num);

    intr_gate_desc_t* gate = &intr_gate_table[num];
    ksym_t const* sym = ksym_get(handler);

    if(gate->mode & GateModeMultiHandler) {
        list_t* list = gate->h.list;
        if(!list) {
            list = list_new();
            gate->h.list = list;
        }
        list_add(list, handler);
        trace("adding handler for interrupt %d: %p <%s> (new handler count: %d)\n", 
            num, handler, sym->name, list_size(list));
    } else {
        trace("setting handler for interrupt %d: %p <%s> (old: %p)\n", 
            num, handler, sym->name, gate->h.handler);
        gate->h.handler = handler;
    }
}

void intr_remove(uint16_t num, intr_handler_t handler) {
    INTR_KERNEL_GUARD;
    if(num >= MAX_INTR)
        fatal("gate %d not available\n", num);

    intr_gate_desc_t* gate = &intr_gate_table[num];

    if(gate->mode & GateModeMultiHandler) {
        list_t* list = gate->h.list;
        if(list) {
            list_remove(list, handler);
            trace("removing handler for %d: %p (new handler count: %d\n", num, handler, list_size(list));
        }
    } else {
        if(gate->h.handler != handler)
            fatal("trying to remove foreign handler for %d: %p != %p\n", num, gate->h.handler, handler);

        gate->h.handler = NULL;
    }
}

void intr_set_mode(uint16_t num, gatemode_t mode) {
    INTR_KERNEL_GUARD;
    if(num >= MAX_INTR)
        fatal("gate %d not available\n", num);

    intr_gate_desc_t* gate = &intr_gate_table[num];

    if(gate->mode & mode)
        return;

    gate->mode = mode;

    if(gate->h.list) {
        list_clear(gate->h.list);

        if(mode != GateModeMultiHandler)
            gate->h.list = list_delete(gate->h.list);
    }

    gate->h.handler = NULL;
}

bool intr_state() {
    register uint64_t rflags = 0;

    asm volatile("pushf; popq %0" : "=r"(rflags));

    return (rflags & FL_IF) != 0;
}

void intr_disable() {
    asm volatile("cli");
    thr_ctx_get()->ifda_cnt++;
}

bool intr_enable(bool doIt) {
    register thr_context_t* ctx = thr_ctx_get();

    if(ctx->ifda_cnt > 0)
        ctx->ifda_cnt--;

    if(ctx->ifda_cnt == 0) {
        if(doIt)
            asm volatile("sti");

        return true;
    }

    return false;
}

void intr_dump_idt() {
    idt_entry_t* idtp = (idt_entry_t*)&_x86_64_idt_vma;
    for(int i = 0; i < 60; ++i, ++idtp) {
        trace("idt %d: [flags: 0x%x], [seg: 0x%x]\n", i, idtp->flags, idtp->seg_sel);
    }
}
