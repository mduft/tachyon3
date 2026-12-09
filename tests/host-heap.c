/* Host-side tests of the kernel heap allocator on top of a fake mmap-backed "physical" memory. */

#include "heap.h"
#include "vmem.h"
#include "vmem_mgmt.h"
#include "pmem.h"
#include "spc.h"
#include "log.h"
#include "mem.h"

/* the kernel headers clash with libc ones, so declare what is needed (Linux). */
extern void* mmap(void* addr, __SIZE_TYPE__ len, int prot, int flags, int fd, long off);
extern int mprotect(void* addr, __SIZE_TYPE__ len, int prot);
extern int madvise(void* addr, __SIZE_TYPE__ len, int advice);
extern int printf(char const* format, ...);
extern void exit(int status);
extern int rand(void);
extern void srand(unsigned seed);
#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_PRIVATE 0x02
#define MAP_ANONYMOUS 0x20
#define MAP_FIXED_NOREPLACE 0x100000
#define MADV_DONTNEED 4

#define ARENA_ADDR  0x300000000000ULL
#define ARENA_SIZE  (64 * 1024 * 1024)

static size_t mapped_pages;
static size_t pmem_fail_after = (size_t)-1;
static size_t freed_pages;
static bool map_fail;

phys_addr_t pmem_alloc(size_t length, off_t align) {
    if(mapped_pages >= pmem_fail_after)
        return 0;
    return 0x1000 * (++mapped_pages);
}

void pmem_free(phys_addr_t phys, size_t length) {
    freed_pages += length / 4096;
}

bool vmem_map(spc_t spc, phys_addr_t phys, void* virt, uint32_t flags) {
    if(map_fail)
        return false;
    return mprotect(virt, 4096, PROT_READ | PROT_WRITE) == 0;
}

void vmem_mgmt_add_global_mapping(phys_addr_t phys, void* virt, uint32_t flags) {}
spc_t spc_current() { return 1; }

void log_write(log_level_t level, char const* format, ...) {
    /* tests that provoke errors silence this by checking the return values instead */
}

uint64_t systime() { return 0; }
void log_record(log_level_t level, char const* prefix, char const* format, ...) {}

void abort(void) {
    printf("abort() called\n");
    exit(2);
    for(;;);
}

#define CHECK(condition) \
    do { \
        if(!(condition)) { \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            return 1; \
        } \
    } while(0)

static heap_t heap;

static int heap_setup(void) {
    void* arena = mmap((void*)ARENA_ADDR, ARENA_SIZE, PROT_NONE,
        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if(arena != (void*)ARENA_ADDR) {
        /* re-use: drop all pages back to PROT_NONE and zero them */
        madvise((void*)ARENA_ADDR, ARENA_SIZE, MADV_DONTNEED);
        mprotect((void*)ARENA_ADDR, ARENA_SIZE, PROT_NONE);
    }

    memset(&heap, 0, sizeof(heap));
    heap.start = ARENA_ADDR;
    heap.end = ARENA_ADDR + ARENA_SIZE;
    heap.space = 1;
    mapped_pages = 0;
    return heap_init(&heap) ? 0 : 1;
}

static int test_basic(void) {
    CHECK(heap_setup() == 0);

    uint8_t* a = heap_alloc(&heap, 10);
    uint8_t* b = heap_alloc(&heap, 100);
    CHECK(a && b && a != b);
    CHECK(((uintptr_t)a % sizeof(uintptr_t)) == 0 && ((uintptr_t)b % sizeof(uintptr_t)) == 0);
    CHECK(heap.state.block_count == 2);

    memset(a, 0xaa, 10);
    memset(b, 0xbb, 100);
    CHECK(a[9] == 0xaa && b[0] == 0xbb);
    CHECK(b >= a + 10 || a >= b + 100);

    heap_free(&heap, a);
    heap_free(&heap, b);
    CHECK(heap.state.block_count == 0 && heap.state.used_bytes == 0);

    /* freed neighbours coalesce, so one big block fits again where both were */
    uint8_t* big = heap_alloc(&heap, 200);
    CHECK(big == a);
    heap_free(&heap, big);
    return 0;
}

static int test_growth(void) {
    CHECK(heap_setup() == 0);
    size_t before = mapped_pages;

    void* huge = heap_alloc(&heap, 5 * 4096);
    CHECK(huge != NULL);
    CHECK(mapped_pages >= before + 5);
    memset(huge, 0x5a, 5 * 4096);
    heap_free(&heap, huge);
    CHECK(heap.state.block_count == 0);
    return 0;
}

static int test_zero_size(void) {
    CHECK(heap_setup() == 0);

    /* enough zero-sized requests to run into the end of the heap several times */
    for(size_t i = 0; i < 2000; ++i)
        CHECK(heap_alloc(&heap, 0) != NULL);
    return 0;
}

static int test_out_of_memory(void) {
    CHECK(heap_setup() == 0);
    pmem_fail_after = mapped_pages;
    void* p = heap_alloc(&heap, 3 * 4096);
    pmem_fail_after = (size_t)-1;
    CHECK(p == NULL);
    return 0;
}

static int test_initial_mapping_failure(void) {
    CHECK(heap_setup() == 0);
    heap_t other = {.start = ARENA_ADDR, .end = ARENA_ADDR + ARENA_SIZE, .space = 1};
    size_t before = freed_pages;
    map_fail = true;
    bool result = heap_init(&other);
    map_fail = false;
    CHECK(!result && freed_pages == before + 1);
    return 0;
}

static int test_realloc(void) {
    CHECK(heap_setup() == 0);

    uint8_t* a = heap_alloc(&heap, 16);
    CHECK(a);
    for(int i = 0; i < 16; ++i) a[i] = (uint8_t)i;

    uint8_t* b = heap_realloc(&heap, a, 3000);
    CHECK(b);
    for(int i = 0; i < 16; ++i) CHECK(b[i] == (uint8_t)i);

    CHECK(heap_realloc(&heap, NULL, 32) != NULL);
    CHECK(heap_realloc(&heap, b, 8) == b);
    return 0;
}

static int test_growth_after_full_realloc(void) {
    CHECK(heap_setup() == 0);

    uint8_t* a = heap_alloc(&heap, 16);
    CHECK(a);
    a = heap_realloc(&heap, a, 4064);
    CHECK(a);
    memset(a, 0x5a, 4064);

    uint8_t* b = heap_alloc(&heap, 32);
    CHECK(b && b >= a + 4064);
    for(size_t i = 0; i < 4064; ++i)
        CHECK(a[i] == 0x5a);
    CHECK(heap.state.block_count == 2);
    heap_free(&heap, b);
    heap_free(&heap, a);
    CHECK(heap.state.block_count == 0 && heap.state.used_bytes == 0);
    return 0;
}

static int test_growth_mapping_failure(void) {
    CHECK(heap_setup() == 0);
    uint8_t* a = heap_alloc(&heap, 16);
    CHECK(a);
    a = heap_realloc(&heap, a, 4064);
    CHECK(a);
    memset(a, 0x5a, 4064);

    size_t before = freed_pages;
    map_fail = true;
    void* b = heap_alloc(&heap, 32);
    map_fail = false;
    CHECK(!b && freed_pages == before + 1);
    for(size_t i = 0; i < 4064; ++i)
        CHECK(a[i] == 0x5a);
    b = heap_alloc(&heap, 32);
    CHECK(b && (uint8_t*)b >= a + 4064);
    heap_free(&heap, b);
    heap_free(&heap, a);
    CHECK(heap.state.block_count == 0 && heap.state.used_bytes == 0);
    return 0;
}

static int test_invalid_free(void) {
    CHECK(heap_setup() == 0);
    uint8_t* a = heap_alloc(&heap, 64);
    size_t blocks = heap.state.block_count;
    heap_free(&heap, a + 8);
    CHECK(heap.state.block_count == blocks);
    return 0;
}

#define SLOTS 256

static int test_stress(void) {
    CHECK(heap_setup() == 0);
    srand(1234);

    struct { uint8_t* ptr; size_t size; uint8_t pattern; } slot[SLOTS];
    memset(slot, 0, sizeof(slot));

    for(int iter = 0; iter < 20000; ++iter) {
        int i = rand() % SLOTS;

        if(slot[i].ptr) {
            for(size_t k = 0; k < slot[i].size; ++k)
                CHECK(slot[i].ptr[k] == slot[i].pattern);
            if(rand() % 4 == 0) {
                size_t nsz = slot[i].size + (size_t)(rand() % 200) + 1;
                uint8_t* np = heap_realloc(&heap, slot[i].ptr, nsz);
                CHECK(np);
                for(size_t k = 0; k < slot[i].size; ++k)
                    CHECK(np[k] == slot[i].pattern);
                slot[i].ptr = np;
                slot[i].size = nsz;
                memset(np, slot[i].pattern, nsz);
            } else {
                heap_free(&heap, slot[i].ptr);
                slot[i].ptr = NULL;
            }
        } else {
            size_t sz = (size_t)(rand() % 3000) + 1;
            uint8_t* p = heap_alloc(&heap, sz);
            CHECK(p);
            slot[i].ptr = p;
            slot[i].size = sz;
            slot[i].pattern = (uint8_t)(rand() | 1);
            memset(p, slot[i].pattern, sz);
        }
    }

    /* no allocation may overlap any other */
    for(int i = 0; i < SLOTS; ++i) {
        if(!slot[i].ptr) continue;
        for(int j = i + 1; j < SLOTS; ++j) {
            if(!slot[j].ptr) continue;
            CHECK(slot[i].ptr + slot[i].size <= slot[j].ptr || slot[j].ptr + slot[j].size <= slot[i].ptr);
        }
    }

    for(int i = 0; i < SLOTS; ++i)
        if(slot[i].ptr) heap_free(&heap, slot[i].ptr);

    CHECK(heap.state.block_count == 0);
    return 0;
}

int main(void) {
    if(test_basic() || test_growth() || test_zero_size() || test_out_of_memory() ||
       test_initial_mapping_failure() || test_realloc() || test_growth_after_full_realloc() ||
       test_growth_mapping_failure() || test_invalid_free() || test_stress())
        return 1;
    printf("Host heap tests passed\n");
    return 0;
}
