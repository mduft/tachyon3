/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once

#include "tachyon.h"

/**
 * Enable shootdowns on the current CPU before it begins scheduled execution.
 * Call with interrupts disabled after the CPU's IDT and local APIC are ready.
 */
void tlb_enable_cpu(void);

/**
 * Service pending invalidation without acquiring locks or changing contexts.
 * Call with interrupts disabled, including while waiting for the kernel lock.
 */
void tlb_poll(void);

/**
 * Flush translations on all participating CPUs and wait for acknowledgements.
 * The caller must hold the global kernel lock once SMP scheduling starts.
 * Interrupts are disabled internally and their nesting restored on completion.
 * Full flushes cover global and user mappings; CPUs
 * entering scheduling later flush before participating. Failure is fatal:
 * the caller must never reuse memory before completion.
 */
void tlb_shootdown(void);

/** Handle the dedicated IPI without saving or modifying a thread context. */
void tlb_interrupt(void);
