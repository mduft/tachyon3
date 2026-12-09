/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "tachyon.h"
#include "thread.h"

#define IRQ_BASE    0x24
#define IRQ_NUM(x)  (IRQ_BASE + x)

typedef enum {
    GateModeSingleHandler   = 0x1,
    GateModeMultiHandler    = 0x2,
    GateModeNotifyAll       = 0x4
} gatemode_t;

typedef struct {
    thr_context_t* ctx; /**< interrupted threads thread context */

    uintptr_t   num;    /**< the interrupt number */
    uintptr_t   code;   /**< the error code, or zero if none */
    uintptr_t   ip;     /**< the interrupted location */
    uintptr_t   cs;     /**< the code segment of the interrupted location. */
    uintptr_t   flags;  /**< the eflags/rflags of the interrupted thread. */

    uintptr_t   sp;     /**< the original stack pointer */
    uintptr_t   ss;     /**< the original stack segment */
} interrupt_t;


typedef bool (*intr_handler_t)(interrupt_t* info);


/**
 * initializes interrupt tables for the dispatcher
 */
void intr_init();

/**
 * Enable interrupts. This decrements a counter until
 * it reaches zero, and then really enables them.
 *
 * @param doIt  whether to really enable interrupts
 * @return      whether interrupts ought to be enabled
 */
bool intr_enable(bool doIt);

/**
 * Disables interrupts. This increments a counter, and
 * only disables if the counter was zero.
 */
void intr_disable();

/**
 * Retrieves the interrupt state on the current cpu.
 *
 * @return true if delivery is on, false otherwise.
 */
bool intr_state();

/**
 * Enable serialized SMP kernel entry on the BSP after initialization, before
 * releasing APs. The BSP takes ownership while its current kernel thread runs.
 */
void intr_smp_enable(void);

/** Enter the SMP kernel critical section from an interrupt with IF clear. */
void intr_smp_enter(void);

/** Leave it after restoring the context, before returning to user or CPU-idle execution. */
void intr_smp_leave(void);

/**
 * Release owned kernel serialization with interrupts disabled. Only use after
 * the old interrupt context is no longer referenced, at shared-scope completion,
 * or during terminal CPU shutdown. No shared object may remain in use.
 */
void intr_smp_release(void);

/**
 * Enter a serialized shared-kernel operation, preserving prior lock ownership.
 * Disables interrupts until intr_kernel_end(). Scopes may nest but must not
 * schedule or retain pointers into mutable shared objects after completion.
 *
 * @return true if this scope acquired the kernel lock.
 */
bool intr_kernel_begin(void);

/**
 * Complete a shared-kernel scope, restoring interrupt nesting and releasing
 * only the ownership acquired by its matching begin.
 *
 * @param acquired value returned by intr_kernel_begin().
 */
void intr_kernel_end(bool* acquired);

/** Function-local scope; cleanup covers every ordinary return and error path. */
#define INTR_KERNEL_GUARD \
    bool _kernel_guard __attribute__((cleanup(intr_kernel_end))) = intr_kernel_begin()

/**
 * Register an interrupt handler for a specific interrupt
 * gate.
 *
 * @param gate      the gate to register a handler for.
 * @param handler   the handler callback.
 */
void intr_add(uint16_t gate, intr_handler_t handler);

/**
 * Removes an interrupt handler for a specific interrupt
 * gate.
 *
 * @param gate      the gate to remove the handler from.
 * @param handler   the handler callback.
 */
void intr_remove(uint16_t gate, intr_handler_t handler);

/**
 * Sets the mode for a gate. Any already registered handler
 * will be lost on mode switch!
 *
 * @param gate      the gate to modify.
 * @param mode      the new gate mode to set. default is GateModeSingleHandler
 */
void intr_set_mode(uint16_t gate, gatemode_t mode);

/**
 * Dumps the IDT to trace for debugging purposes.
 */
void intr_dump_idt();
