/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once

#include "tachyon.h"

/**
 * Read firmware physical memory.
 *
 * @param context caller-owned reader state.
 * @param address physical address of the first byte.
 * @param buffer  destination for the bytes.
 * @param length  number of bytes to read.
 * @return        true on success.
 */
typedef bool (*acpi_read_t)(void* context, uint64_t address, void* buffer, size_t length);

/**
 * Visit an enabled processor listed in the MADT.
 *
 * @param context caller-owned visitor state.
 * @param apic_id processor's local APIC or x2APIC ID.
 * @return        true to continue, false to stop with AcpiVisitorFailed.
 */
typedef bool (*acpi_cpu_visitor_t)(void* context, uint32_t apic_id);

/** Result of scanning firmware for enabled processors. */
typedef enum {
    AcpiOk,
    AcpiNotFound,
    AcpiInvalid,
    AcpiReadFailed,
    AcpiVisitorFailed
} acpi_status_t;

/**
 * Discover enabled processors through the legacy BIOS RSDP and ACPI MADT.
 *
 * Checks signatures, checksums, table bounds, and MADT entry lengths before
 * invoking the visitor. The reader and visitor contexts are independent. If a
 * visitor fails, earlier visits cannot be rolled back by this function.
 *
 * @param read          physical-memory reader.
 * @param read_context  reader state.
 * @param visit         callback for each enabled processor.
 * @param visit_context visitor state.
 * @return              discovery status; AcpiNotFound means no RSDP or MADT.
 */
acpi_status_t acpi_visit_cpus(acpi_read_t read, void* read_context,
                              acpi_cpu_visitor_t visit, void* visit_context);
