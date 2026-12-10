/* Host tests for bounded ACPI processor discovery. */
#include "acpi.h"
#include "mem.h"

extern int printf(char const* format, ...);

#define MEMORY_SIZE 0x100000u
#define RSDP 0xe0000u
#define ROOT 0xe1000u
#define MADT 0xe2000u
#define FADT 0xe3000u
#define DSDT 0xe4000u
#define SSDT 0xe5000u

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

static void power_fixture(bool xsdt) {
    fixture(xsdt);
    uint8_t* root = memory + ROOT;
    put32(root + 4, xsdt ? 52 : 44);
    put32(root + (xsdt ? 44 : 40), FADT);
    fix_checksum(root, xsdt ? 52 : 44, 9);

    uint8_t* fadt = memory + FADT;
    memcpy(fadt, "FACP", 4);
    put32(fadt + 4, 268);
    put32(fadt + 40, DSDT);
    put32(fadt + 48, 0xb2);
    fadt[52] = 0xf1;
    put32(fadt + 56, 0x600);
    put32(fadt + 64, 0x604);
    fadt[88] = 4;
    fadt[89] = 2;
    put32(fadt + 112, 1u << 10);
    fadt[116] = 1;
    fadt[117] = 8;
    fadt[119] = 1;
    put32(fadt + 120, 0xcf9);
    fadt[128] = 6;
    fix_checksum(fadt, 268, 9);

    static uint8_t const aml[] = {
        0x10, 0x0f, '\\', 0,
        0x08, '_', 'S', '5', '_', 0x12, 0x06, 2, 0x0a, 5, 0x0a, 6
    };
    uint8_t* dsdt = memory + DSDT;
    memcpy(dsdt, "DSDT", 4);
    put32(dsdt + 4, 36 + sizeof(aml));
    memcpy(dsdt + 36, aml, sizeof(aml));
    fix_checksum(dsdt, 36 + sizeof(aml), 9);
}

static void fix_power_tables(void) {
    fix_checksum(memory + FADT, 268, 9);
    fix_checksum(memory + DSDT, (size_t)memory[DSDT + 4], 9);
}

static int power_tests(void) {
    acpi_power_info_t power;
    power_fixture(false);
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(power.s5_available && power.sleep_a == 5 && power.sleep_b == 6);
    CHECK(power.pm1a.space == 1 && power.pm1a.address == 0x604 && power.pm1a.width == 16);
    CHECK(power.pm1a_status.address == 0x600 && power.pm1a_status.width == 16);
    CHECK(power.smi_command == 0xb2 && power.acpi_enable == 0xf1);
    CHECK(power.reset_available && power.reset.address == 0xcf9 && power.reset_value == 6);
    CHECK(!power.hardware_reduced && !power.pm1b.address);

    power_fixture(true);
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk && power.s5_available);
    memory[FADT + 172] = 0;
    memory[FADT + 173] = 16;
    memory[FADT + 175] = 2;
    put32(memory + FADT + 176, 0xfed00000);
    put32(memory + FADT + 68, 0x608);
    fix_power_tables();
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(power.s5_available && power.pm1a.space == 0 && power.pm1a.address == 0xfed00000);
    CHECK(power.pm1b.address == 0x608);

    power_fixture(false);
    put32(memory + FADT + 112, (1u << 10) | (1u << 20));
    memory[FADT + 244] = 0;
    memory[FADT + 245] = 8;
    memory[FADT + 247] = 1;
    put32(memory + FADT + 248, 0xfed00100);
    memory[FADT + 257] = 8;
    memory[FADT + 259] = 1;
    put32(memory + FADT + 260, 0xfed00101);
    fix_power_tables();
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(power.s5_available && power.hardware_reduced && power.sleep_control.address == 0xfed00100 &&
          power.sleep_status.address == 0xfed00101);

    power_fixture(false);
    memory[DSDT + 36 + 13] = 8;
    fix_power_tables();
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(!power.s5_available && power.reset_available);

    power_fixture(false);
    memory[DSDT + 36 + 10] = 0x3f;
    fix_power_tables();
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(!power.s5_available && power.reset_available);

    power_fixture(false);
    memory[DSDT + 40] ^= 1;
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(!power.s5_available && power.reset_available);

    power_fixture(false);
    memory[FADT + 118] = 1;
    fix_power_tables();
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(power.s5_available && !power.reset_available);

    power_fixture(false);
    memory[FADT + 172] = 2;
    memory[FADT + 173] = 16;
    put32(memory + FADT + 176, 0x604);
    fix_power_tables();
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(!power.s5_available && power.reset_available);

    power_fixture(false);
    put32(memory + FADT + 140, DSDT + 0x100);
    fix_power_tables();
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(!power.s5_available && power.reset_available);

    power_fixture(false);
    static uint8_t const fake[] = {
        0x08, 'D', 'A', 'T', 'A', 0x11, 0x0d, 0x0a, 10,
        0x08, '_', 'S', '5', '_', 0x12, 0x04, 2, 0, 0
    };
    memcpy(memory + DSDT + 36, fake, sizeof(fake));
    put32(memory + DSDT + 4, 36 + sizeof(fake));
    fix_power_tables();
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(!power.s5_available && power.reset_available);

    power_fixture(false);
    uint8_t* s5_ssdt = memory + SSDT;
    memcpy(s5_ssdt, "SSDT", 4);
    put32(s5_ssdt + 4, 52);
    memcpy(s5_ssdt + 36, memory + DSDT + 36, 16);
    fix_checksum(s5_ssdt, 52, 9);
    put32(memory + DSDT + 4, 36);
    fix_checksum(memory + DSDT, 36, 9);
    put32(memory + ROOT + 4, 48);
    put32(memory + ROOT + 44, SSDT);
    fix_checksum(memory + ROOT, 48, 9);
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(power.s5_available && power.sleep_a == 5 && power.sleep_b == 6);

    power_fixture(false);
    uint8_t* ssdt = memory + SSDT;
    static uint8_t const ssdt_method[] = { 0x14, 0x06, '_', 'P', 'T', 'S', 1 };
    memcpy(ssdt, "SSDT", 4);
    put32(ssdt + 4, 36 + sizeof(ssdt_method));
    memcpy(ssdt + 36, ssdt_method, sizeof(ssdt_method));
    fix_checksum(ssdt, 36 + sizeof(ssdt_method), 9);
    put32(memory + ROOT + 4, 48);
    put32(memory + ROOT + 44, SSDT);
    fix_checksum(memory + ROOT, 48, 9);
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(!power.s5_available && power.reset_available);

    power_fixture(false);
    uint8_t* method_dsdt = memory + DSDT;
    static uint8_t const preparation[] = { 0x14, 0x06, '_', 'P', 'T', 'S', 1 };
    memcpy(method_dsdt + 52, preparation, sizeof(preparation));
    put32(method_dsdt + 4, 52 + sizeof(preparation));
    fix_power_tables();
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(!power.s5_available && power.reset_available);

    power_fixture(false);
    uint8_t* dsdt = memory + DSDT;
    static uint8_t const duplicate[] = {
        0x08, '_', 'S', '5', '_', 0x12, 0x04, 2, 0, 0
    };
    memcpy(dsdt + 52, duplicate, sizeof(duplicate));
    put32(dsdt + 4, 52 + sizeof(duplicate));
    fix_power_tables();
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(!power.s5_available && power.reset_available);

    power_fixture(false);
    put32(memory + FADT + 4, 116);
    fix_checksum(memory + FADT, 116, 9);
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(power.s5_available && !power.reset_available);

    power_fixture(false);
    memory[FADT + 116] = 0;
    memory[FADT + 117] = 32;
    memory[FADT + 119] = 3;
    put32(memory + FADT + 120, 0xfed00200);
    fix_power_tables();
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiOk);
    CHECK(power.reset_available && power.reset.space == 0 &&
          power.reset.width == 32 && power.reset.address == 0xfed00200);

    power_fixture(false);
    memory[FADT + 9] ^= 1;
    CHECK(acpi_discover_power(read_memory, NULL, &power) == AcpiInvalid);
    return 0;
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
    CHECK(power_tests() == 0);
    printf("Host ACPI tests passed\n");
    return 0;
}
