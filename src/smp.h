/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once

#include "acpi.h"

/**
 * Start discovered xAPIC application processors once on the BSP with interrupts disabled.
 * The BSP must have initialized the LAPIC, topology, memory and TSC first.
 * Each AP acknowledges its identity and remains parked without scheduling.
 * Startup resources are retained for the kernel lifetime, including on timeout.
 *
 * @param read    physical-memory reader.
 * @param context reader state.
 */
void smp_start(acpi_read_t read, void* context);

/**
 * Get the number of APs that acknowledged startup, including those subsequently released.
 *
 * @return count excluding the BSP.
 */
size_t smp_parked_count(void);

/**
 * Release successfully started APs into the scheduler. Call once on the BSP
 * after all shared initialization and per-CPU idle threads are ready, with
 * interrupts disabled.
 */
void smp_schedule_aps(void);

/**
 * Stop every successfully started AP before the BSP halts. Terminal operation,
 * called by the BSP lifecycle thread with interrupts disabled, kernel ownership,
 * and no resource locks or shared-kernel scopes held. Temporarily drops kernel
 * ownership so APs can finish operations and acknowledge their stop interrupts.
 * Removes stopped CPUs from TLB participation; timeout or IPI failure is fatal.
 */
void smp_halt_aps(void);
