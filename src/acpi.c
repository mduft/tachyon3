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

#define ACPI_TABLE_LIMIT (1024u * 1024u)

static acpi_status_t bounded_table(acpi_reader_t const* reader, uint64_t address,
                                   uint8_t* header, uint32_t* length) {
    if(!read_bytes(reader, address, header, ACPI_HEADER_SIZE))
        return AcpiReadFailed;
    *length = read_u32(header + 4);
    if(*length < ACPI_HEADER_SIZE || *length > ACPI_TABLE_LIMIT ||
       address > (uint64_t)-1 - *length)
        return AcpiInvalid;
    return checksum(reader, address, *length);
}

static bool aml_get(acpi_reader_t const* reader, uint64_t* pos, uint64_t end, uint8_t* byte) {
    if(*pos >= end || !read_bytes(reader, *pos, byte, 1))
        return false;
    ++*pos;
    return true;
}

static bool aml_package_end(acpi_reader_t const* reader, uint64_t* pos,
                            uint64_t end, uint64_t* package_end) {
    uint64_t start = *pos;
    uint8_t lead;
    if(!aml_get(reader, pos, end, &lead))
        return false;
    unsigned int follow = lead >> 6;
    uint32_t length = follow ? lead & 0x0f : lead & 0x3f;
    for(unsigned int i = 0; i < follow; ++i) {
        uint8_t byte;
        if(!aml_get(reader, pos, end, &byte))
            return false;
        length |= (uint32_t)byte << (4 + 8 * i);
    }
    if(length < *pos - start || length > end - start)
        return false;
    *package_end = start + length;
    return true;
}

static bool aml_nameseg_char(uint8_t c, bool first) {
    return c == '_' || (c >= 'A' && c <= 'Z') || (!first && c >= '0' && c <= '9');
}

static bool aml_name(acpi_reader_t const* reader, uint64_t* pos, uint64_t end,
                     bool* s5, bool* preparation) {
    uint8_t c;
    if(!aml_get(reader, pos, end, &c))
        return false;
    bool root = c == '\\';
    if(root && !aml_get(reader, pos, end, &c))
        return false;
    bool parent = false;
    while(c == '^') {
        parent = true;
        if(!aml_get(reader, pos, end, &c))
            return false;
    }
    unsigned int segments = 1;
    if(c == 0) {
        *s5 = false;
        if(preparation)
            *preparation = false;
        return true;
    }
    if(c == 0x2e) {
        segments = 2;
        if(!aml_get(reader, pos, end, &c))
            return false;
    } else if(c == 0x2f) {
        if(!aml_get(reader, pos, end, &c) || !c)
            return false;
        segments = c;
        if(!aml_get(reader, pos, end, &c))
            return false;
    }
    char name[4];
    for(unsigned int segment = 0; segment < segments; ++segment) {
        for(unsigned int i = 0; i < 4; ++i) {
            if((segment || i) && !aml_get(reader, pos, end, &c))
                return false;
            if(!aml_nameseg_char(c, i == 0))
                return false;
            name[i] = c;
        }
    }
    *s5 = !parent && segments == 1 && memcmp(name, "_S5_", 4) == 0;
    if(preparation)
        *preparation = !parent && segments == 1 &&
                       (!memcmp(name, "_PTS", 4) || !memcmp(name, "_GTS", 4) ||
                        !memcmp(name, "_TTS", 4));
    return true;
}

static bool aml_integer(acpi_reader_t const* reader, uint64_t* pos, uint64_t end,
                        uint64_t* value) {
    uint8_t op;
    if(!aml_get(reader, pos, end, &op))
        return false;
    if(op == 0 || op == 1 || op == 0xff) {
        *value = op == 0xff ? (uint64_t)-1 : op;
        return true;
    }
    unsigned int size = op == 0x0a ? 1 : op == 0x0b ? 2 :
                        op == 0x0c ? 4 : op == 0x0e ? 8 : 0;
    if(!size)
        return false;
    *value = 0;
    for(unsigned int i = 0; i < size; ++i) {
        uint8_t byte;
        if(!aml_get(reader, pos, end, &byte))
            return false;
        *value |= (uint64_t)byte << (i * 8);
    }
    return true;
}

static bool aml_skip_data(acpi_reader_t const* reader, uint64_t* pos, uint64_t end) {
    uint8_t op;
    if(*pos >= end || !read_bytes(reader, *pos, &op, 1))
        return false;
    if(op == 0x11 || op == 0x12 || op == 0x13) {
        ++*pos;
        uint64_t package_end;
        if(!aml_package_end(reader, pos, end, &package_end))
            return false;
        *pos = package_end;
        return true;
    }
    if(op == 0x0d) {
        ++*pos;
        do {
            if(!aml_get(reader, pos, end, &op))
                return false;
        } while(op);
        return true;
    }
    if(op == 0 || op == 1 || op == 0xff || (op >= 0x0a && op <= 0x0c) || op == 0x0e) {
        uint64_t value;
        return aml_integer(reader, pos, end, &value);
    }
    bool ignored;
    return aml_name(reader, pos, end, &ignored, NULL);
}

static bool aml_s5_package(acpi_reader_t const* reader, uint64_t* pos, uint64_t end,
                           uint8_t* a, uint8_t* b) {
    uint8_t op, elements;
    uint64_t package_end, first, second;
    if(!aml_get(reader, pos, end, &op) || op != 0x12 ||
       !aml_package_end(reader, pos, end, &package_end) ||
       !aml_get(reader, pos, package_end, &elements) || elements < 2 ||
       !aml_integer(reader, pos, package_end, &first) ||
       !aml_integer(reader, pos, package_end, &second) || first > 7 || second > 7)
        return false;
    *a = first;
    *b = second;
    *pos = package_end;
    return true;
}

static bool aml_walk_s5(acpi_reader_t const* reader, uint64_t start, uint64_t end,
                        uint8_t* a, uint8_t* b, bool* found, unsigned int depth) {
    if(depth > 8)
        return false;
    uint64_t pos = start;
    while(pos < end) {
        uint8_t op;
        if(!aml_get(reader, &pos, end, &op))
            return false;
        if(op == 0x08) {
            bool s5, preparation;
            if(!aml_name(reader, &pos, end, &s5, &preparation) || preparation)
                return false;
            if(s5) {
                if(*found || !aml_s5_package(reader, &pos, end, a, b))
                    return false;
                *found = true;
            } else if(!aml_skip_data(reader, &pos, end)) {
                return false;
            }
        } else if(op == 0x10 || op == 0x14) {
            uint64_t package_end;
            if(!aml_package_end(reader, &pos, end, &package_end))
                return false;
            uint8_t root[2];
            bool root_scope = op == 0x10 && package_end - pos >= 2 &&
                              read_bytes(reader, pos, root, sizeof(root)) &&
                              root[0] == '\\' && root[1] == 0;
            bool s5, preparation;
            if(!aml_name(reader, &pos, package_end, &s5, &preparation))
                return false;
            if(op == 0x14) {
                uint8_t flags;
                if(s5 || preparation || !aml_get(reader, &pos, package_end, &flags))
                    return false;
            } else if(root_scope &&
                      !aml_walk_s5(reader, pos, package_end, a, b, found, depth + 1)) {
                return false;
            }
            pos = package_end;
        } else if(op == 0x15) {
            bool ignored;
            uint8_t byte;
            bool preparation;
            if(!aml_name(reader, &pos, end, &ignored, &preparation) || preparation ||
               !aml_get(reader, &pos, end, &byte) || !aml_get(reader, &pos, end, &byte))
                return false;
        } else if(op == 0x5b) {
            uint8_t ext;
            if(!aml_get(reader, &pos, end, &ext))
                return false;
            if(ext >= 0x81 && ext <= 0x87) {
                uint64_t package_end;
                if(!aml_package_end(reader, &pos, end, &package_end))
                    return false;
                pos = package_end;
            } else if(ext == 0x80) {
                bool ignored;
                uint8_t space;
                if(!aml_name(reader, &pos, end, &ignored, NULL) ||
                   !aml_get(reader, &pos, end, &space) ||
                   !aml_skip_data(reader, &pos, end) || !aml_skip_data(reader, &pos, end))
                    return false;
            } else if(ext == 0x01 || ext == 0x02) {
                bool ignored;
                uint8_t flags;
                if(!aml_name(reader, &pos, end, &ignored, NULL) ||
                   (ext == 0x01 && !aml_get(reader, &pos, end, &flags)))
                    return false;
            } else {
                return false;
            }
        } else {
            return false;
        }
    }
    return true;
}

static bool acpi_find_s5(acpi_reader_t const* reader, uint64_t root, uint32_t root_length,
                         size_t stride, uint64_t dsdt, uint8_t* a, uint8_t* b) {
    uint8_t header[ACPI_HEADER_SIZE];
    uint32_t length;
    if(bounded_table(reader, dsdt, header, &length) != AcpiOk ||
       memcmp(header, "DSDT", 4))
        return false;
    bool found = false;
    if(!aml_walk_s5(reader, dsdt + ACPI_HEADER_SIZE, dsdt + length, a, b, &found, 0))
        return false;
    for(uint32_t offset = ACPI_HEADER_SIZE; offset < root_length; offset += stride) {
        uint8_t entry[8];
        if(!read_bytes(reader, root + offset, entry, stride))
            return false;
        uint64_t address = stride == 8 ? read_u64(entry) : read_u32(entry);
        if(!address || !read_bytes(reader, address, header, sizeof(header)))
            return false;
        if(memcmp(header, "SSDT", 4))
            continue;
        if(bounded_table(reader, address, header, &length) != AcpiOk ||
           !aml_walk_s5(reader, address + ACPI_HEADER_SIZE, address + length, a, b, &found, 0))
            return false;
    }
    return found;
}

static bool acpi_register(uint8_t const* gas, unsigned int minimum, acpi_register_t* reg) {
    uint8_t space = gas[0], width = gas[1], offset = gas[2], access = gas[3];
    uint64_t address = read_u64(gas + 4);
    if((space != 0 && space != 1) || offset ||
       (width != 8 && width != 16 && width != 32) || width < minimum ||
       (access && access != (width == 8 ? 1 : width == 16 ? 2 : 3)) ||
       !address || (address & (width / 8 - 1)) ||
       (space == 1 && address > 0x10000u - width / 8))
        return false;
    reg->address = address;
    reg->space = space;
    reg->width = width;
    return true;
}

static bool acpi_legacy_register(uint32_t address, uint8_t length, acpi_register_t* reg) {
    if((length != 2 && length != 4) || !address ||
       address > 0x10000u - length || (address & (length - 1)))
        return false;
    reg->address = address;
    reg->space = 1;
    reg->width = length * 8;
    return true;
}

static bool acpi_event_register(uint8_t const* table, uint32_t length,
                                size_t extended_offset, size_t legacy_offset,
                                acpi_register_t* reg) {
    uint8_t block_length = table[88];
    if(block_length != 4 && block_length != 8)
        return false;
    if(length >= extended_offset + 12 && read_u64(table + extended_offset + 4)) {
        uint8_t gas[12];
        memcpy(gas, table + extended_offset, sizeof(gas));
        if(gas[1] < block_length * 4)
            return false;
        gas[1] = block_length * 4;
        return acpi_register(gas, 16, reg);
    }
    return acpi_legacy_register(read_u32(table + legacy_offset), block_length / 2, reg);
}

acpi_status_t acpi_discover_power(acpi_read_t read, void* read_context,
                                  acpi_power_info_t* result) {
    if(!read || !result)
        return AcpiInvalid;
    acpi_reader_t reader = { read, read_context };
    uint64_t root;
    bool xsdt;
    acpi_status_t status = find_rsdp(&reader, &root, &xsdt);
    if(status != AcpiOk)
        return status;
    uint8_t header[ACPI_HEADER_SIZE];
    uint32_t length;
    status = bounded_table(&reader, root, header, &length);
    if(status != AcpiOk)
        return status;
    size_t stride = xsdt ? 8 : 4;
    if(memcmp(header, xsdt ? "XSDT" : "RSDT", 4) || (length - ACPI_HEADER_SIZE) % stride)
        return AcpiInvalid;
    uint32_t root_length = length;
    uint64_t fadt = 0;
    for(uint32_t offset = ACPI_HEADER_SIZE; offset < length; offset += stride) {
        uint8_t entry[8];
        if(!read_bytes(&reader, root + offset, entry, stride))
            return AcpiReadFailed;
        uint64_t address = xsdt ? read_u64(entry) : read_u32(entry);
        if(!address || !read_bytes(&reader, address, header, sizeof(header)))
            return AcpiReadFailed;
        if(!memcmp(header, "FACP", 4)) {
            if(fadt)
                return AcpiInvalid;
            fadt = address;
        }
    }
    if(!fadt)
        return AcpiNotFound;
    status = bounded_table(&reader, fadt, header, &length);
    if(status != AcpiOk)
        return status;
    if(length < 116)
        return AcpiInvalid;
    uint8_t table[268] = {0};
    size_t count = length < sizeof(table) ? length : sizeof(table);
    if(!read_bytes(&reader, fadt, table, count))
        return AcpiReadFailed;
    acpi_power_info_t info = {0};
    uint32_t flags = read_u32(table + 112);
    info.hardware_reduced = (flags & (1u << 20)) != 0;
    if((flags & (1u << 10)) && length >= 129 &&
       acpi_register(table + 116, 8, &info.reset)) {
        info.reset_available = true;
        info.reset_value = table[128];
    }
    bool controls;
    if(info.hardware_reduced) {
        controls = length >= 268 && acpi_register(table + 244, 8, &info.sleep_control) &&
                   info.sleep_control.width == 8 &&
                   acpi_register(table + 256, 8, &info.sleep_status) &&
                   info.sleep_status.width == 8;
    } else {
        bool extended_a = length >= 184 && read_u64(table + 176) != 0;
        bool extended_b = length >= 196 && read_u64(table + 188) != 0;
        controls = extended_a ? acpi_register(table + 172, 16, &info.pm1a) :
                                acpi_legacy_register(read_u32(table + 64), table[89], &info.pm1a);
        uint32_t legacy_b = read_u32(table + 68);
        if(controls && (extended_b || legacy_b))
            controls = extended_b ? acpi_register(table + 184, 16, &info.pm1b) :
                                    acpi_legacy_register(legacy_b, table[89], &info.pm1b);
        if(controls)
            controls = acpi_event_register(table, length, 148, 56, &info.pm1a_status);
        bool event_b = read_u32(table + 60) ||
                       (length >= 172 && read_u64(table + 164));
        if(controls && event_b)
            controls = acpi_event_register(table, length, 160, 60, &info.pm1b_status);
        uint32_t smi = read_u32(table + 48);
        if(smi <= 0xffff) {
            info.smi_command = smi;
            info.acpi_enable = table[52];
        }
    }
    uint64_t dsdt = length >= 148 ? read_u64(table + 140) : 0;
    if(!dsdt)
        dsdt = read_u32(table + 40);
    if(controls && dsdt)
        info.s5_available = acpi_find_s5(&reader, root, root_length,
                                         stride, dsdt, &info.sleep_a, &info.sleep_b);
    *result = info;
    return AcpiOk;
}
