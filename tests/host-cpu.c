/* Host tests for CPU-local preparation with sparse firmware APIC IDs. */
#include "cpu.h"
#include "thread.h"
#include "acpi.h"
#include "dyngdt.h"
#include "tss.h"
#include "lapic.h"
#include "kheap.h"
#include "vmem_mgmt.h"
#include "log.h"
#include "smp.h"

extern void* malloc(__SIZE_TYPE__ size);
extern void* realloc(void* ptr, __SIZE_TYPE__ size);
extern void free(void* ptr);
extern int printf(char const* format, ...);
extern void exit(int status);

static size_t allocation_count;
static size_t fail_allocation;
static size_t outstanding;

void* kheap_alloc(size_t bytes) {
    if(++allocation_count == fail_allocation)
        return NULL;
    void* ptr = malloc(bytes);
    if(ptr)
        ++outstanding;
    return ptr;
}

void* kheap_realloc(void* ptr, size_t bytes) {
    if(++allocation_count == fail_allocation)
        return NULL;
    void* result = realloc(ptr, bytes);
    if(result && !ptr)
        ++outstanding;
    return result;
}

void kheap_free(void* ptr) {
    if(ptr)
        --outstanding;
    free(ptr);
}

bool intr_state(void) { return false; }
void dyngdt_init_and_lock(void) {}
void dyngdt_activate_and_unlock(void) {}
void dyngdt_set(uint16_t sel, uintptr_t base, uint32_t limit, uint32_t flags,
                uint8_t dpl, bool large, bool sys) {}
void tss_init(void) {}
void lapic_init(void) {}
void thr_ctx_cpu_init(void) {}
void smp_start(acpi_read_t read, void* context) {}
cpuid_t lapic_cpuid(void) { return 3; }
void* vmem_mgmt_map(phys_addr_t phys) { return NULL; }
void vmem_mgmt_unmap(void* ptr) {}
void log_write(log_level_t level, char const* format, ...) {}
void log_record(log_level_t level, char const* prefix, char const* format, ...) {}
uint64_t systime(void) { return 0; }
void abort(void) { exit(2); for(;;); }

acpi_status_t acpi_visit_cpus(acpi_read_t read, void* read_context,
                              acpi_cpu_visitor_t visit, void* context) {
    uint32_t ids[] = { 0x1234, 3, 200 };
    for(size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); ++i)
        if(!visit(context, ids[i]))
            return AcpiVisitorFailed;
    return AcpiOk;
}

#define CHECK(condition) \
    do { \
        if(!(condition)) { \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            return 1; \
        } \
    } while(0)

int main(int argc, char** argv) {
    if(argc > 1)
        fail_allocation = (size_t)(argv[1][0] - '0');
    cpu_locals(0)->context->ifda_cnt = 2;
    cpu_bsp_init();
    cpu_locals_t* bsp = cpu_locals(3);
    CHECK(bsp->context->ifda_cnt == 2);

    bool discovered = cpu_discover();
    if(fail_allocation) {
        CHECK(!discovered && !cpu_discovered_count());
        CHECK(cpu_locals(3) == bsp && outstanding == 0);
    } else {
        CHECK(discovered && cpu_discovered_count() == 3);
        cpu_locals_t* first = cpu_locals(0x1234);
        cpu_locals_t* second = cpu_locals(200);
        CHECK(cpu_locals(3) == bsp);
        CHECK(first != second && first != bsp && second != bsp);
        CHECK(first->context != second->context && first->context != bsp->context);
        CHECK(!first->context->ifda_cnt && !second->context->ifda_cnt);
        first->context->ifda_cnt = 1;
        CHECK(!second->context->ifda_cnt && bsp->context->ifda_cnt == 2);
    }
    printf("Host CPU-local tests passed\n");
    return 0;
}
