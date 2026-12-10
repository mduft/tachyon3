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

/** A supported ACPI generic address: system memory or I/O, 8/16/32-bit. */
typedef struct {
    uint64_t address; /**< Physical address or I/O port. */
    uint8_t space;    /**< 0 for system memory, 1 for system I/O. */
    uint8_t width;    /**< Register width in bits. */
} acpi_register_t;

/**
 * Power facilities independently discovered from a validated FADT.
 * A false availability flag means the corresponding operation is unsupported.
 */
typedef struct {
    bool s5_available;          /**< A bounded, literal root _S5_ was found. */
    bool reset_available;       /**< A supported FADT reset register was found. */
    bool hardware_reduced;      /**< Use sleep_control instead of PM1 control. */
    acpi_register_t pm1a;       /**< Primary legacy PM1 control register. */
    acpi_register_t pm1b;       /**< Optional secondary control; address zero means absent. */
    acpi_register_t pm1a_status; /**< Primary legacy PM1 event status register. */
    acpi_register_t pm1b_status; /**< Optional secondary event status register. */
    acpi_register_t sleep_control; /**< Hardware-reduced sleep control register. */
    acpi_register_t sleep_status; /**< Hardware-reduced sleep status register. */
    acpi_register_t reset;      /**< Reset register. */
    uint16_t smi_command;       /**< ACPI-enable SMI I/O port, or zero. */
    uint8_t acpi_enable;        /**< Value to write to smi_command. */
    uint8_t sleep_a;            /**< S5 sleep type for PM1a or reduced hardware. */
    uint8_t sleep_b;            /**< S5 sleep type for PM1b. */
    uint8_t reset_value;        /**< Value to write to reset. */
} acpi_power_info_t;

/**
 * Discover FADT reset and S5 registers from legacy BIOS ACPI tables.
 *
 * Checks table signatures, checksums and bounded sizes. S5 accepts only a
 * literal root Name(_S5_, Package(...)) found in the DSDT or SSDTs by a
 * bounded AML namespace walker; recognized root _PTS/_GTS/_TTS methods are
 * rejected and no AML is executed. Unsupported
 * registers or AML leave the corresponding availability flag false without
 * preventing the other operation. System-memory registers require callers
 * to use uncached mappings. No firmware pointers are retained.
 *
 * @param read          physical-memory reader.
 * @param read_context  caller-owned reader state.
 * @param result        receives facilities on AcpiOk; unchanged otherwise.
 * @return              discovery status; AcpiNotFound if no FADT exists.
 */
acpi_status_t acpi_discover_power(acpi_read_t read, void* read_context,
                                  acpi_power_info_t* result);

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
