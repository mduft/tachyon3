/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once

/** Initialize the PS/2 keyboard after the I/O APIC, before enabling interrupts. */
void console_init(void);
