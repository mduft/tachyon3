/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "acpi.h"
#include "mem.h"

#define ACPI_HEADER_SIZE 36u
#define MADT_HEADER_SIZE 44u

typedef struct {
    acpi_read_t read;
    void* context;
} acpi_reader_t;

static bool read_bytes(acpi_reader_t const* reader, uint64_t address, void* buffer, size_t size) {
    if(size && address > (uint64_t)-1 - (size - 1))
        return false;
    return reader->read(reader->context, address, buffer, size);
}

static uint32_t read_u32(uint8_t const* bytes) {
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static uint64_t read_u64(uint8_t const* bytes) {
    return (uint64_t)read_u32(bytes) | ((uint64_t)read_u32(bytes + 4) << 32);
}

static acpi_status_t checksum(acpi_reader_t const* reader, uint64_t address, uint32_t length) {
    uint8_t bytes[128];
    uint8_t sum = 0;
    if(length && address > (uint64_t)-1 - (length - 1))
        return AcpiInvalid;
    while(length) {
        size_t count = length < sizeof(bytes) ? length : sizeof(bytes);
        if(!read_bytes(reader, address, bytes, count))
            return AcpiReadFailed;
        for(size_t i = 0; i < count; ++i)
            sum += bytes[i];
        address += count;
        length -= count;
    }
    return sum ? AcpiInvalid : AcpiOk;
}

static acpi_status_t find_rsdp_range(acpi_reader_t const* reader, uint32_t start,
                                     uint32_t end, uint64_t* root, bool* xsdt) {
    uint8_t rsdp[36];
    for(uint32_t address = start; address <= end - 20; address += 16) {
        if(!read_bytes(reader, address, rsdp, 20))
            return AcpiReadFailed;
        if(memcmp(rsdp, "RSD PTR ", 8))
            continue;
        acpi_status_t status = checksum(reader, address, 20);
        if(status == AcpiReadFailed)
            return status;
        if(status != AcpiOk)
            continue;
        if(rsdp[15] < 2) {
            *root = read_u32(rsdp + 16);
            *xsdt = false;
            return *root ? AcpiOk : AcpiInvalid;
        }
        if(end - address < sizeof(rsdp))
            return AcpiInvalid;
        if(!read_bytes(reader, address, rsdp, sizeof(rsdp)))
            return AcpiReadFailed;
        uint32_t length = read_u32(rsdp + 20);
        if(length < sizeof(rsdp) || length > end - address)
            return AcpiInvalid;
        status = checksum(reader, address, length);
        if(status != AcpiOk)
            return status;
        *root = read_u64(rsdp + 24);
        *xsdt = *root != 0;
        if(!*xsdt)
            *root = read_u32(rsdp + 16);
        return *root ? AcpiOk : AcpiInvalid;
    }
    return AcpiNotFound;
}

static acpi_status_t find_rsdp(acpi_reader_t const* reader, uint64_t* root, bool* xsdt) {
    uint8_t segment[2];
    if(!read_bytes(reader, 0x40e, segment, sizeof(segment)))
        return AcpiReadFailed;
    uint32_t ebda = ((uint32_t)segment[0] | ((uint32_t)segment[1] << 8)) << 4;
    if(ebda && ebda <= 0x9fc00) {
        acpi_status_t status = find_rsdp_range(reader, ebda, ebda + 1024, root, xsdt);
        if(status != AcpiNotFound)
            return status;
    }
    return find_rsdp_range(reader, 0xe0000, 0x100000, root, xsdt);
}

static acpi_status_t table_header(acpi_reader_t const* reader, uint64_t address,
                                  uint8_t* header, uint32_t* length) {
    if(!read_bytes(reader, address, header, ACPI_HEADER_SIZE))
        return AcpiReadFailed;
    *length = read_u32(header + 4);
    if(*length < ACPI_HEADER_SIZE)
        return AcpiInvalid;
    return checksum(reader, address, *length);
}

static acpi_status_t madt_walk(acpi_reader_t const* reader, uint64_t address, uint32_t length,
                               acpi_cpu_visitor_t visit, void* context) {
    uint32_t offset = MADT_HEADER_SIZE;
    while(offset < length) {
        uint8_t entry[16];
        if(length - offset < 2)
            return AcpiInvalid;
        if(!read_bytes(reader, address + offset, entry, 2))
            return AcpiReadFailed;
        uint8_t size = entry[1];
        if(size < 2 || size > length - offset)
            return AcpiInvalid;
        if(entry[0] == 0 || entry[0] == 9) {
            uint8_t required = entry[0] == 0 ? 8 : 16;
            if(size < required)
                return AcpiInvalid;
            if(!read_bytes(reader, address + offset, entry, required))
                return AcpiReadFailed;
            uint32_t id = entry[0] == 0 ? entry[3] : read_u32(entry + 4);
            uint32_t flags = read_u32(entry + (entry[0] == 0 ? 4 : 8));
            if(visit && (flags & 1) && !visit(context, id))
                return AcpiVisitorFailed;
        }
        offset += size;
    }
    return AcpiOk;
}

acpi_status_t acpi_visit_cpus(acpi_read_t read, void* read_context,
                              acpi_cpu_visitor_t visit, void* visit_context) {
    if(!read || !visit)
        return AcpiInvalid;
    acpi_reader_t reader = { read, read_context };
    uint64_t root;
    bool xsdt;
    acpi_status_t status = find_rsdp(&reader, &root, &xsdt);
    if(status != AcpiOk)
        return status;
    uint8_t header[ACPI_HEADER_SIZE];
    uint32_t length;
    status = table_header(&reader, root, header, &length);
    if(status != AcpiOk)
        return status;
    size_t stride = xsdt ? 8 : 4;
    if(memcmp(header, xsdt ? "XSDT" : "RSDT", 4) ||
       (length - ACPI_HEADER_SIZE) % stride)
        return AcpiInvalid;
    for(uint32_t offset = ACPI_HEADER_SIZE; offset < length; offset += stride) {
        uint8_t entry[8];
        if(!read_bytes(&reader, root + offset, entry, stride))
            return AcpiReadFailed;
        uint64_t address = xsdt ? read_u64(entry) : read_u32(entry);
        if(!address)
            return AcpiInvalid;
        if(!read_bytes(&reader, address, header, sizeof(header)))
            return AcpiReadFailed;
        if(memcmp(header, "APIC", 4))
            continue;
        uint32_t madt_length;
        status = table_header(&reader, address, header, &madt_length);
        if(status != AcpiOk)
            return status;
        if(madt_length < MADT_HEADER_SIZE)
            return AcpiInvalid;
        status = madt_walk(&reader, address, madt_length, NULL, NULL);
        return status == AcpiOk ? madt_walk(&reader, address, madt_length, visit, visit_context) : status;
    }
    return AcpiNotFound;
}
