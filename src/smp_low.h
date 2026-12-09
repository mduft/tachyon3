/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once

#include "acpi.h"

/**
 * Find a conventional-memory page suitable for a SIPI trampoline.
 *
 * This validates the BIOS conventional-memory and EBDA boundaries, requires
 * a complete available Multiboot memory-map page, excludes overlapping
 * non-available map entries and bootloader objects, and fails closed for
 * unsupported Multiboot information. It only identifies a page; the caller
 * must keep it reserved and prevent real-mode users from modifying it.
 *
 * @param read         physical-memory reader.
 * @param context      reader state.
 * @param info         physical address of the Multiboot information.
 * @param start        inclusive minimum physical address to consider.
 * @param page         receives the page address on success.
 * @return             true if a suitable page was found.
 */
bool smp_low_find(acpi_read_t read, void* context, uint32_t info,
                  phys_addr_t start, phys_addr_t* page);
