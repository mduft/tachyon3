/* copyright (c) 2011 by markus duft <markus.duft@ssi-schaefer.com>
 * this file is part of the 'tachyon' operating system. */

#include "cpu.h"
#include "thread.h"
#include "dyngdt.h"
#include "tss.h"
#include "acpi.h"
#include "vmem_mgmt.h"
#include "paging.h"
#include "smp.h"

#include <extp.h>
#include <kheap.h>
#include <mem.h>
#include <log.h>
#include <string.h>

#include "gdt.h"
#include "lapic.h"

typedef struct {
    uint32_t id;
    cpu_locals_t locals;
    thr_context_t bootstrap;
} cpu_record_t;

static cpu_record_t _bsp_record;
static cpu_record_t* _bsp_record_pointer = &_bsp_record;
static cpu_record_t** _cpu_records = &_bsp_record_pointer;
static size_t _cpu_record_count = 1;
static bool _cpuinit = false;
static uint32_t* _discovered;
static size_t _discovered_count;
static bool _discovery_attempted;
static uint64_t _physical_limit;

typedef struct {
    uint32_t* ids;
    size_t count;
    size_t capacity;
} cpu_discovery_t;

static thr_context_t _dummy_context;
static cpu_locals_t _dummy_bsplocals = { .context = &_dummy_context };

static void cpu_init(void) {
    if(intr_state())
        fatal("interrupts shall not be enabled in cpu_init!\n");
    thr_ctx_cpu_init();

    dyngdt_init_and_lock();

    dyngdt_set(GDT_KCODE64, 0, 0xFFFFFFFF, GDT_TYPE_CODE | GDT_TYPE_CODE_READ_ENABLE, RING_KERNEL, true, false);
    dyngdt_set(GDT_KDATA64, 0, 0xFFFFFFFF, GDT_TYPE_DATA_WRITE_ENABLE, RING_KERNEL, true, false);

    dyngdt_set(GDT_UCODE64, 0, 0xFFFFFFFF, GDT_TYPE_CODE | GDT_TYPE_CODE_READ_ENABLE, RING_USERSPACE, true, false);
    dyngdt_set(GDT_UDATA64, 0, 0xFFFFFFFF, GDT_TYPE_DATA_WRITE_ENABLE, RING_USERSPACE, true, false);

    tss_init();

    dyngdt_activate_and_unlock();

    /* now set the IST bits in the IDT (currently done in idt.S) */

    /* finally, activate the local APIC */
    lapic_init();

    uint32_t id = lapic_cpuid();

    _bsp_record.id = id;
    _bsp_record.locals.context = &_bsp_record.bootstrap;
    _bsp_record.locals.online = true;
    trace("cpu %d: locals at %p\n", id, &_bsp_record.locals);

    /* give some information on what we're on. */
    cpuid_leaf_t leaf;

    leaf = cpuid(CPUID_01H);
    info("cpu %d: family: %d, model: %d, stepping: %d\n", id,
        CPUID_01H_V_FAMILY(leaf), CPUID_01H_V_MODEL(leaf), CPUID_01H_V_STEPPING(leaf));
    info("cpu %d: extended family: %d, extended model: %d\n", id,
        CPUID_01H_V_EX_FAMILY(leaf), CPUID_01H_V_EX_MODEL(leaf));

    leaf = cpuid(CPUID_8_0H);
    uint32_t max_leaf = CPUID_8_0H_MAX_EXTID(leaf);

    if(max_leaf >= CPUID_8_04H) {
        union {
            char buf[52];
            uint32_t data[13];
        } u;
        size_t i = 0;
        memset(u.buf, 0, sizeof(u.buf));

        #define set_leaf \
            u.data[i++] = leaf.ax; \
            u.data[i++] = leaf.bx; \
            u.data[i++] = leaf.cx; \
            u.data[i++] = leaf.dx;

        leaf = cpuid(CPUID_8_02H);
        set_leaf
        leaf = cpuid(CPUID_8_03H);
        set_leaf
        leaf = cpuid(CPUID_8_04H);
        set_leaf

        info("cpu %d: %s\n", id, u.buf);
    }
}

void cpu_bsp_init() {
    cpu_init();
    _bsp_record.bootstrap = _dummy_context;
    _cpuinit = true;
}

static bool cpu_firmware_read(void* context, uint64_t address, void* buffer, size_t length) {
    uint64_t limit = *(uint64_t const*)context;
    if(address >= limit || length > limit - address)
        return false;
    uint8_t* out = buffer;
    while(length) {
        size_t offset = address & (PAGE_SIZE_4K - 1);
        size_t count = min(length, PAGE_SIZE_4K - offset);
        void* page = vmem_mgmt_map((phys_addr_t)(address - offset));
        memcpy(out, (uint8_t*)page + offset, count);
        vmem_mgmt_unmap(page);
        address += count;
        out += count;
        length -= count;
    }
    return true;
}

bool cpu_read_firmware(void* context, uint64_t address, void* buffer, size_t length) {
    (void)context;
    if(!_physical_limit)
        return false;
    return cpu_firmware_read(&_physical_limit, address, buffer, length);
}

bool cpu_physical_range(uint64_t address, size_t length) {
    return _physical_limit && address < _physical_limit && length <= _physical_limit - address;
}

static bool cpu_discovery_add(void* context, uint32_t id) {
    cpu_discovery_t* result = context;
    for(size_t i = 0; i < result->count; ++i)
        if(result->ids[i] == id)
            return false;
    if(result->count == result->capacity) {
        size_t capacity = result->capacity ? result->capacity * 2 : 4;
        if(capacity < result->capacity || capacity > (size_t)-1 / sizeof(*result->ids))
            return false;
        uint32_t* ids = kheap_realloc(result->ids, capacity * sizeof(*ids));
        if(!ids)
            return false;
        result->ids = ids;
        result->capacity = capacity;
    }
    result->ids[result->count++] = id;
    return true;
}

static bool cpu_prepare_records(cpu_discovery_t const* topology) {
    if(topology->count > (size_t)-1 / sizeof(cpu_record_t*))
        return false;
    cpu_record_t** records = kheap_alloc(topology->count * sizeof(*records));
    if(!records)
        return false;
    size_t count = 0;
    for(size_t i = 0; i < topology->count; ++i) {
        uint32_t id = topology->ids[i];
        cpu_record_t* record;
        if(id == _bsp_record.id) {
            record = &_bsp_record;
        } else {
            record = kheap_alloc(sizeof(*record));
            if(!record)
                goto fail;
            memset(record, 0, sizeof(*record));
            record->id = id;
            record->locals.context = &record->bootstrap;
        }
        size_t position = count;
        while(position && records[position - 1]->id > id) {
            records[position] = records[position - 1];
            --position;
        }
        records[position] = record;
        ++count;
    }

    /* No AP can run yet, so the complete immutable index can be published here. */
    _cpu_records = records;
    _cpu_record_count = count;
    return true;

fail:
    for(size_t i = 0; i < count; ++i)
        if(records[i] != &_bsp_record)
            kheap_free(records[i]);
    kheap_free(records);
    return false;
}

bool cpu_discover(void) {
    if(!_cpuinit || _discovery_attempted || intr_state()) {
        error("CPU topology discovery requires initialized BSP and disabled interrupts, and may run only once\n");
        return false;
    }
    _discovery_attempted = true;
    unsigned int physical_bits = 36;
    if(cpuid(CPUID_8_0H).ax >= 0x80000008u) {
        physical_bits = cpuid(0x80000008u).ax & 0xff;
        if(physical_bits < 32 || physical_bits > 52) {
            error("invalid physical address width: %d\n", physical_bits);
            return false;
        }
    }
    uint64_t physical_limit = 1ULL << physical_bits;
    _physical_limit = physical_limit;
    cpu_discovery_t result = {0};
    acpi_status_t status = acpi_visit_cpus(cpu_firmware_read, &physical_limit, cpu_discovery_add, &result);
    bool found_bsp = false;
    for(size_t i = 0; i < result.count; ++i)
        if(result.ids[i] == cpu_current_id())
            found_bsp = true;
    if(status != AcpiOk || !found_bsp) {
        warn("CPU topology discovery failed (status %d, BSP found %d)\n", status, found_bsp);
        if(result.ids)
            kheap_free(result.ids);
        return false;
    }
    if(!cpu_prepare_records(&result)) {
        warn("cannot allocate CPU-local state\n");
        kheap_free(result.ids);
        return false;
    }
    _discovered = result.ids;
    _discovered_count = result.count;
    info("ACPI discovered %ld enabled CPUs\n", _discovered_count);
    return true;
}

void cpu_start_aps(void) {
    if(_discovered_count)
        smp_start(cpu_firmware_read, &_physical_limit);
}

size_t cpu_discovered_count(void) {
    return _discovered_count;
}

bool cpu_discovered_id(size_t index, uint32_t* id) {
    if(!id || index >= _discovered_count)
        return false;
    *id = _discovered[index];
    return true;
}

cpuid_leaf_t cpuid(uint32_t leaf) {
    cpuid_leaf_t res;

    asm volatile("cpuid" : "=a"(res.ax), "=b"(res.bx), "=c"(res.cx), "=d"(res.dx) : "a"(leaf));

    return res;
}

cpu_locals_t* cpu_locals(uint32_t id) {
    if(!_cpuinit)
        return &_dummy_bsplocals;

    size_t first = 0, last = _cpu_record_count;
    while(first < last) {
        size_t middle = first + (last - first) / 2;
        cpu_record_t* record = _cpu_records[middle];
        if(id == record->id)
            return &record->locals;
        if(id < record->id)
            last = middle;
        else
            first = middle + 1;
    }
    fatal("invalid cpu id: %u\n", id);
}

uint32_t cpu_current_id() {
    if(!_cpuinit)
        return 0;

    return lapic_cpuid();
}
