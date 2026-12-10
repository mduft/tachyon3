/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once

/**
 * Detect ACPI power control and enable ACPI mode if required. Call on the BSP
 * after CPU firmware discovery and timer calibration, before AP startup.
 */
void power_init(void);

/**
 * Execute a pending power request after all user processes have exited and
 * APs have stopped. Called only by the lifecycle worker on the BSP with
 * interrupts disabled. Returns only if no request exists or hardware fails.
 */
void power_execute(void);
