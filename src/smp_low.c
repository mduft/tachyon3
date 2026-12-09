/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "smp_low.h"
#include "mem.h"
#include "pmem.h"

#define LOW_END 0xa0000u
#define LOW_PAGES (LOW_END / PMEM_PAGESIZE)
#define MBOOT_MEMMAP 0x40u
#define MBOOT_CMDLINE 0x04u
#define MBOOT_MODS 0x08u
#define MBOOT_LOADER_NAME 0x200u
#define MBOOT_VBE 0x800u
#define MBOOT_FRAMEBUFFER 0x1000u
#define MBOOT_SUPPORTED (0x03u | MBOOT_CMDLINE | MBOOT_MODS | MBOOT_MEMMAP | \
                         MBOOT_LOADER_NAME | MBOOT_VBE | MBOOT_FRAMEBUFFER)

typedef struct {
    bool available[LOW_PAGES];
    bool blocked[LOW_PAGES];
} low_pages_t;

static uint32_t low_u32(uint8_t const* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t low_u16(uint8_t const* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint64_t low_u64(uint8_t const* p) {
    return (uint64_t)low_u32(p) | ((uint64_t)low_u32(p + 4) << 32);
}

static void low_block(low_pages_t* pages, uint64_t address, uint64_t length) {
    if(!length || address >= LOW_END)
        return;
    uint64_t end = length > LOW_END - address ? LOW_END : address + length;
    for(size_t i = address / PMEM_PAGESIZE; i < LOW_PAGES && i * PMEM_PAGESIZE < end; ++i)
        pages->blocked[i] = true;
}

/* An unbounded string or opaque object may extend to the end of low memory. */
static bool low_block_tail(low_pages_t* pages, uint32_t address) {
    if(!address)
        return false;
    if(address < LOW_END)
        low_block(pages, address, LOW_END - address);
    return true;
}

static bool low_mmap(acpi_read_t read, void* context, uint32_t address,
                     uint32_t length, low_pages_t* pages) {
    uint64_t end = (uint64_t)address + length;
    if(!address || end > 0x100000000ULL)
        return false;
    low_block(pages, address, length);
    for(uint64_t cursor = address; cursor < end;) {
        uint8_t entry[24];
        if(end - cursor < sizeof(entry) || !read(context, cursor, entry, sizeof(entry)))
            return false;
        uint32_t size = low_u32(entry);
        if(size < 20 || (uint64_t)size + 4 > end - cursor)
            return false;
        uint64_t base = low_u64(entry + 4);
        uint64_t bytes = low_u64(entry + 12);
        if(bytes && base > (uint64_t)-1 - bytes)
            return false;
        if(low_u32(entry + 20) == 1) {
            uint64_t limit = base + bytes;
            for(size_t i = 1; i < LOW_PAGES; ++i) {
                uint64_t start = i * PMEM_PAGESIZE;
                if(start >= base && start + PMEM_PAGESIZE <= limit)
                    pages->available[i] = true;
            }
        } else {
            low_block(pages, base, bytes);
        }
        cursor += (uint64_t)size + 4;
    }
    return true;
}

static bool low_modules(acpi_read_t read, void* context, uint32_t address,
                        uint32_t count, low_pages_t* pages) {
    uint64_t length = (uint64_t)count * 16;
    if(count && (!address || (uint64_t)address + length > 0x100000000ULL))
        return false;
    low_block(pages, address, length);
    for(uint32_t i = 0; i < count; ++i) {
        uint8_t module[16];
        if(!read(context, (uint64_t)address + (uint64_t)i * 16, module, sizeof(module)))
            return false;
        uint32_t start = low_u32(module);
        uint32_t end = low_u32(module + 4);
        uint32_t name = low_u32(module + 8);
        if(end < start || (name && !low_block_tail(pages, name)))
            return false;
        low_block(pages, start, end - start);
    }
    return true;
}

bool smp_low_find(acpi_read_t read, void* context, uint32_t info,
                  phys_addr_t start, phys_addr_t* page) {
    if(!read || !info || !page)
        return false;
    *page = 0;
    uint8_t bda[2], mbi[116];
    if(!read(context, 0x413, bda, sizeof(bda)))
        return false;
    uint32_t limit = ((uint32_t)bda[0] | ((uint32_t)bda[1] << 8)) * 1024;
    if(limit < 2 * PMEM_PAGESIZE || limit > LOW_END)
        return false;
    if(!read(context, 0x40e, bda, sizeof(bda)))
        return false;
    uint32_t ebda = ((uint32_t)bda[0] | ((uint32_t)bda[1] << 8)) << 4;
    if(ebda && (ebda < PMEM_PAGESIZE || ebda > LOW_END))
        return false;
    if(ebda && ebda < limit)
        limit = ebda;
    if(!read(context, info, mbi, 88))
        return false;
    uint32_t flags = low_u32(mbi);
    if(!(flags & MBOOT_MEMMAP) || (flags & ~MBOOT_SUPPORTED))
        return false;
    size_t info_size = (flags & MBOOT_FRAMEBUFFER) ? sizeof(mbi) : 88;
    if(info_size > 88 && !read(context, (uint64_t)info + 88, mbi + 88, info_size - 88))
        return false;

    low_pages_t pages;
    memset(&pages, 0, sizeof(pages));
    low_block(&pages, info, info_size);
    if(flags & MBOOT_VBE) {
        low_block(&pages, low_u32(mbi + 72), 512);
        low_block(&pages, low_u32(mbi + 76), 256);
        uint32_t interface = ((uint32_t)low_u16(mbi + 82) << 4) + low_u16(mbi + 84);
        low_block(&pages, interface, low_u16(mbi + 86));
    }
    if(flags & MBOOT_FRAMEBUFFER) {
        low_block(&pages, low_u64(mbi + 88), (uint64_t)low_u32(mbi + 96) * low_u32(mbi + 104));
        if(mbi[109] == 0)
            low_block(&pages, low_u32(mbi + 110), (uint64_t)low_u16(mbi + 114) * 3);
    }
    if(!low_mmap(read, context, low_u32(mbi + 48), low_u32(mbi + 44), &pages) ||
       ((flags & MBOOT_CMDLINE) && !low_block_tail(&pages, low_u32(mbi + 16))) ||
       ((flags & MBOOT_LOADER_NAME) && !low_block_tail(&pages, low_u32(mbi + 64))) ||
       ((flags & MBOOT_MODS) && !low_modules(read, context, low_u32(mbi + 24),
                                             low_u32(mbi + 20), &pages)))
        return false;
    for(size_t i = 1; i < LOW_PAGES && (i + 1) * PMEM_PAGESIZE <= limit; ++i) {
        if(i * PMEM_PAGESIZE >= start && pages.available[i] && !pages.blocked[i]) {
            *page = i * PMEM_PAGESIZE;
            return true;
        }
    }
    return false;
}
