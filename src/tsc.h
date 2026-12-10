/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include <tachyon.h>

/**
 * Reads the timestamp counter with compiler and CPU serialization on both
 * sides. Requires a CPU with TSC support. Does not correct cross-CPU offsets.
 *
 * @return the current timestamp counter value.
 */
uint64_t tsc_read();

/**
 * Reads the timestamp counter and IA32_TSC_AUX with serialization.
 * Requires tsc_init() and RDTSCP support; otherwise aborts the kernel.
 * IA32_TSC_AUX is firmware/hypervisor-defined until explicitly programmed;
 * this kernel does not initialize it, so it must not be used as a CPU ID.
 *
 * @param [out] timer   the timestamp counter value.
 * @param [out] cpuid   the IA32_TSC_AUX value, not necessarily a CPU ID.
 */
void tsc_read_p(uint64_t* timer, uint32_t* cpuid);

/**
 * retrieves the calibrated speed that the TSC is running at
 * (estimated)
 */
uint64_t tsc_hz();

/**
 * Calibrates once on the BSP before starting APs, with interrupts disabled
 * and the RTC IRQ routed and enabled. Temporarily enables interrupts and
 * measures five 16-period windows at 128 Hz, requiring a consistent majority.
 * Restores the RTC rate and disabled interrupt state. Aborts on missing TSC,
 * inconsistent samples or exhaustion of a finite polling budget; the budget
 * bounds iterations, not wall time. Warns when invariant rate is not promised.
 * Calibration alone cannot establish cross-CPU synchronization or detect
 * consistently coalesced RTC interrupts.
 */
void tsc_init();
