/* Host tests for bounded ACPI processor discovery. */
#include "acpi.h"
#include "mem.h"

extern int printf(char const* format, ...);

#define MEMORY_SIZE 0x100000u
#define RSDP 0xe0000u
#define ROOT 0xe1000u
#define MADT 0xe2000u

static uint8_t memory[MEMORY_SIZE];
static uint32_t ids[4];
static size_t id_count;
static bool reject_visit;

#define CHECK(condition) \
    do { \
        if(!(condition)) { \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            return 1; \
        } \
    } while(0)

static void put32(uint8_t* p, uint32_t value) {
    for(unsigned int i = 0; i < 4; ++i)
        p[i] = value >> (i * 8);
}

static void fix_checksum(uint8_t* p, size_t length, size_t offset) {
    p[offset] = 0;
    uint8_t sum = 0;
    for(size_t i = 0; i < length; ++i)
        sum += p[i];
    p[offset] = (uint8_t)(0 - sum);
}

static bool read_memory(void* context, uint64_t address, void* buffer, size_t length) {
    if(address > MEMORY_SIZE || length > MEMORY_SIZE - address)
        return false;
    memcpy(buffer, memory + address, length);
    return true;
}

static bool visit(void* context, uint32_t id) {
    if(reject_visit || id_count == sizeof(ids) / sizeof(ids[0]))
        return false;
    ids[id_count++] = id;
    return true;
}

static void fixture(bool xsdt) {
    memset(memory, 0, sizeof(memory));
    id_count = 0;
    reject_visit = false;
    uint8_t* rsdp = memory + RSDP;
    memcpy(rsdp, "RSD PTR ", 8);
    rsdp[15] = xsdt ? 2 : 0;
    put32(rsdp + 16, ROOT);
    if(xsdt) {
        put32(rsdp + 20, 36);
        put32(rsdp + 24, ROOT);
    }
    fix_checksum(rsdp, 20, 8);
    if(xsdt)
        fix_checksum(rsdp, 36, 32);

    uint8_t* root = memory + ROOT;
    memcpy(root, xsdt ? "XSDT" : "RSDT", 4);
    put32(root + 4, xsdt ? 44 : 40);
    put32(root + 36, MADT);
    fix_checksum(root, xsdt ? 44 : 40, 9);

    uint8_t* madt = memory + MADT;
    memcpy(madt, "APIC", 4);
    put32(madt + 4, 76);
    madt[44] = 0;
    madt[45] = 8;
    madt[47] = 3;
    put32(madt + 48, 1);
    madt[52] = 0;
    madt[53] = 8;
    madt[55] = 7; /* disabled */
    madt[60] = 9;
    madt[61] = 16;
    put32(madt + 64, 0x1234);
    put32(madt + 68, 1);
    fix_checksum(madt, 76, 9);
}

static acpi_status_t discover(void) {
    return acpi_visit_cpus(read_memory, NULL, visit, NULL);
}

int main(void) {
    fixture(false);
    CHECK(discover() == AcpiOk);
    CHECK(id_count == 2 && ids[0] == 3 && ids[1] == 0x1234);
    fixture(true);
    CHECK(discover() == AcpiOk && id_count == 2);

    fixture(true);
    put32(memory + RSDP + 24, 0);
    fix_checksum(memory + RSDP, 36, 32);
    memcpy(memory + ROOT, "RSDT", 4);
    put32(memory + ROOT + 4, 40);
    fix_checksum(memory + ROOT, 40, 9);
    CHECK(discover() == AcpiOk && id_count == 2);

    fixture(false);
    memory[0x40e] = 0x00;
    memory[0x40f] = 0x90;
    memcpy(memory + 0x90000, memory + RSDP, 20);
    memset(memory + RSDP, 0, 20);
    CHECK(discover() == AcpiOk && id_count == 2);

    fixture(false);
    memory[MADT + 45] = 0;
    fix_checksum(memory + MADT, 76, 9);
    CHECK(discover() == AcpiInvalid && id_count == 0);

    fixture(false);
    memory[MADT + 53] = 1;
    fix_checksum(memory + MADT, 76, 9);
    CHECK(discover() == AcpiInvalid && id_count == 0);

    fixture(false);
    memory[MADT + 74] ^= 1;
    CHECK(discover() == AcpiInvalid && id_count == 0);

    fixture(true);
    memory[RSDP + 32] ^= 1;
    CHECK(discover() == AcpiInvalid && id_count == 0);

    fixture(false);
    put32(memory + ROOT + 36, MEMORY_SIZE - 4);
    fix_checksum(memory + ROOT, 40, 9);
    CHECK(discover() == AcpiReadFailed && id_count == 0);

    fixture(false);
    reject_visit = true;
    CHECK(discover() == AcpiVisitorFailed);

    memset(memory, 0, sizeof(memory));
    CHECK(discover() == AcpiNotFound);
    printf("Host ACPI tests passed\n");
    return 0;
}
