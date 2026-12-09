/* Host tests for identifying a safe SIPI trampoline page. */
#include "smp_low.h"
#include "mem.h"
#include "pmem.h"

extern int printf(char const* format, ...);

#define MEMORY_SIZE 0x200000u
#define INFO 0x110000u
#define MMAP 0x111000u
#define MODULES 0x112000u
static uint8_t memory[MEMORY_SIZE];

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

static void put64(uint8_t* p, uint64_t value) {
    put32(p, value);
    put32(p + 4, value >> 32);
}

static bool read_memory(void* context, uint64_t address, void* buffer, size_t length) {
    if(address > MEMORY_SIZE || length > MEMORY_SIZE - address)
        return false;
    memcpy(buffer, memory + address, length);
    return true;
}

static void mmap_entry(unsigned int index, uint64_t address, uint64_t length, uint32_t type) {
    uint8_t* entry = memory + MMAP + index * 24;
    put32(entry, 20);
    put64(entry + 4, address);
    put64(entry + 12, length);
    put32(entry + 20, type);
}

static void fixture(void) {
    memset(memory, 0, sizeof(memory));
    memory[0x413] = 0x80; /* 640 KiB */
    memory[0x414] = 2;
    memory[0x40f] = 0x90; /* EBDA at 0x90000 */
    put32(memory + INFO, 0x48);
    put32(memory + INFO + 20, 1);
    put32(memory + INFO + 24, MODULES);
    put32(memory + INFO + 44, 24);
    put32(memory + INFO + 48, MMAP);
    put32(memory + MODULES, 0x120000);
    put32(memory + MODULES + 4, 0x130000);
    mmap_entry(0, 0, 0xa0000, 1);
}

static phys_addr_t find(void) {
    phys_addr_t page = 123;
    if(!smp_low_find(read_memory, NULL, INFO, 0, &page))
        return 0;
    return page;
}

int main(void) {
    fixture();
    CHECK(find() == 0x1000);
    phys_addr_t next;
    CHECK(smp_low_find(read_memory, NULL, INFO, 0x3000, &next) && next == 0x3000);
    mmap_entry(1, 0x1001, 1, 2);
    put32(memory + INFO + 44, 48);
    CHECK(find() == 0x2000);
    put32(memory + MODULES, 0x2001);
    put32(memory + MODULES + 4, 0x3001);
    CHECK(find() == 0x4000);
    put32(memory + MODULES + 8, 0x4001);
    CHECK(find() == 0);

    fixture();
    put32(memory + INFO + 16, 0x1800);
    put32(memory + INFO, 0x4c);
    CHECK(find() == 0);
    fixture();
    put32(memory + INFO + 44, 23);
    CHECK(find() == 0);
    fixture();
    put32(memory + MMAP, 19);
    CHECK(find() == 0);
    fixture();
    put64(memory + MMAP + 4, (uint64_t)-1 - 4);
    put64(memory + MMAP + 12, 8);
    CHECK(find() == 0);
    fixture();
    put32(memory + INFO, 0x68); /* ELF metadata is not yet supported. */
    CHECK(find() == 0);
    fixture();
    put32(memory + INFO, 0x1848);
    put32(memory + INFO + 72, 0x1000);
    put32(memory + INFO + 76, 0x2000);
    put64(memory + INFO + 88, 0x3000);
    put32(memory + INFO + 96, 0x1000);
    put32(memory + INFO + 104, 1);
    memory[INFO + 109] = 1;
    CHECK(find() == 0x4000);
    fixture();
    memory[0x413] = 4;
    memory[0x414] = 0;
    CHECK(find() == 0);
    fixture();
    memory[0x40e] = 0;
    memory[0x40f] = 1; /* EBDA starts at the first page. */
    CHECK(find() == 0);
    fixture();
    put32(memory + INFO + 24, MEMORY_SIZE - 8);
    CHECK(find() == 0);
    printf("Host SIPI low-memory tests passed\n");
    return 0;
}
