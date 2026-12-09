/* Host-side tests of the physical memory manager with stubbed-out platform services. */

#include "pmem.h"
#include "bmap.h"
#include "kheap.h"
#include "spl.h"
#include "vmem.h"
#include "spc.h"
#include "log.h"
#include "ldsym.h"
#include "paging.h"
#include "mem.h"
#include "intr.h"
#include "extp.h"
#include "string.h"

extern void* malloc(__SIZE_TYPE__ size);
extern void free(void* ptr);
extern int printf(char const* format, ...);
extern void exit(int status);


heap_t kheap;
static size_t interrupt_depth;
static size_t lock_depth;
static bool lock_error;
static bool interrupts_enabled = true;
static bool populate_low_memory;

void* heap_alloc(heap_t* heap, size_t size) { return malloc(size); }
void heap_free(heap_t* heap, void* ptr) { free(ptr); }
void* kheap_alloc(size_t size) { return heap_alloc(&kheap, size); }
void kheap_free(void* ptr) { heap_free(&kheap, ptr); }
void kheap_init() {}
void spl_init(spinlock_t* lock) {}
void spl_lock(spinlock_t* lock) {
    if(!interrupt_depth || lock_depth)
        lock_error = true;
    ++lock_depth;
}
void spl_unlock(spinlock_t* lock) {
    if(!interrupt_depth || lock_depth != 1)
        lock_error = true;
    --lock_depth;
}
bool intr_state(void) { return interrupts_enabled; }
void intr_disable(void) {
    interrupts_enabled = false;
    ++interrupt_depth;
}
bool intr_enable(bool enable) {
    if(!interrupt_depth) {
        lock_error = true;
        return false;
    }
    --interrupt_depth;
    if(!interrupt_depth && enable)
        interrupts_enabled = true;
    return interrupt_depth == 0;
}
void extp_iterate(char const* tag, extp_iterator_func_t callback) {
    if(populate_low_memory && strcmp(tag, EXTP_PMEM_REGION) == 0) {
        /* Adjacent regions are deliberately registered in reverse order. */
        pmem_add(0x80000, 0x20000);
        pmem_add(0, 0x80000);
        pmem_reserve(PMEM_PAGESIZE, PMEM_PAGESIZE);
    }
}
spc_t spc_current() { return 1; }
uint64_t systime() { return 0; }

phys_addr_t vmem_resolve(spc_t spc, void* virt) {
    /* pmem adds the offset into the 2M page itself, so only return the page base. */
    return (uintptr_t)virt - ((uintptr_t)virt & (PAGE_SIZE_2M - 1));
}

void log_write(log_level_t level, char const* format, ...) {}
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

#define SECOND_START 0x10000000ULL
#define SECOND_PAGES 256

static int test_pmem(void) {
    pmem_init();

    pmem_info_t info = pmem_info();
    CHECK(info.alloc_pages == 0 && info.free_pages == 32);

    pmem_add(SECOND_START, SECOND_PAGES * PMEM_PAGESIZE);
    info = pmem_info();
    CHECK(info.free_pages == 32 + SECOND_PAGES);

    /* adding ranges that are already managed must not create overlapping regions */
    pmem_add(SECOND_START + 4 * PMEM_PAGESIZE, 8 * PMEM_PAGESIZE);
    pmem_add(SECOND_START, SECOND_PAGES * PMEM_PAGESIZE);
    info = pmem_info();
    CHECK(info.free_pages == 32 + SECOND_PAGES);

    /* the first region is the bootstrap pool: exactly 32 pages may ever come out of it,
     * everything after must come from the second region. */
    phys_addr_t pages[32 + SECOND_PAGES];
    size_t first_pool = 0;
    for(size_t i = 0; i < 32 + SECOND_PAGES; ++i) {
        pages[i] = pmem_alloc(PMEM_PAGESIZE, PMEM_PAGESIZE);
        CHECK(pages[i] % PMEM_PAGESIZE == 0);
        if(pages[i] >= SECOND_START) {
            CHECK(pages[i] < SECOND_START + SECOND_PAGES * PMEM_PAGESIZE);
        } else {
            first_pool++;
        }
        for(size_t j = 0; j < i; ++j)
            CHECK(pages[i] != pages[j]);
    }
    CHECK(first_pool == 32);

    info = pmem_info();
    CHECK(info.free_pages == 0 && info.alloc_pages == 32 + SECOND_PAGES);

    /* freed pages come back, and can be reserved exactly once */
    pmem_free(pages[40], PMEM_PAGESIZE);
    info = pmem_info();
    CHECK(info.free_pages == 1);
    CHECK(pmem_reserve(pages[40], PMEM_PAGESIZE));
    CHECK(!pmem_reserve(pages[40], PMEM_PAGESIZE));
    CHECK(pmem_info().free_pages == 0);

    pmem_free(pages[40], PMEM_PAGESIZE);
    CHECK(pmem_alloc(PMEM_PAGESIZE, PMEM_PAGESIZE) == pages[40]);

    /* freeing unmanaged memory is ignored */
    pmem_free(0x5000, PMEM_PAGESIZE);
    CHECK(pmem_info().free_pages == 0);
    return 0;
}

static int test_aligned_alloc(void) {
    /* the second region starts aligned; free a few pages and ask for alignment inside it */
    for(size_t i = 0; i < 8; ++i)
        pmem_free(SECOND_START + (i + 16) * PMEM_PAGESIZE, PMEM_PAGESIZE);

    phys_addr_t p = pmem_alloc(PMEM_PAGESIZE, 4 * PMEM_PAGESIZE);
    CHECK(p % (4 * PMEM_PAGESIZE) == 0);
    CHECK(p >= SECOND_START + 16 * PMEM_PAGESIZE && p < SECOND_START + 24 * PMEM_PAGESIZE);
    return 0;
}

static int test_bounded_alloc(void) {
    phys_addr_t low = SECOND_START + 32 * PMEM_PAGESIZE;
    phys_addr_t high = low + 8 * PMEM_PAGESIZE;
    pmem_free(low, 8 * PMEM_PAGESIZE);
    CHECK(pmem_reserve(low + 2 * PMEM_PAGESIZE, PMEM_PAGESIZE));

    size_t before = pmem_info().free_pages;
    CHECK(pmem_try_alloc_range(low, high, 0, PMEM_PAGESIZE) == 0);
    CHECK(pmem_try_alloc_range(low + 1, high, PMEM_PAGESIZE, PMEM_PAGESIZE) == 0);
    CHECK(pmem_try_alloc_range(low, high - 1, PMEM_PAGESIZE, PMEM_PAGESIZE) == 0);
    CHECK(pmem_try_alloc_range(high, low, PMEM_PAGESIZE, PMEM_PAGESIZE) == 0);
    CHECK(pmem_try_alloc_range(low, high, PMEM_PAGESIZE + 1, PMEM_PAGESIZE) == 0);
    CHECK(pmem_try_alloc_range(low, high, PMEM_PAGESIZE, 3 * PMEM_PAGESIZE) == 0);
    CHECK(pmem_try_alloc_range(low, high, 9 * PMEM_PAGESIZE, PMEM_PAGESIZE) == 0);
    CHECK(pmem_info().free_pages == before);

    CHECK(pmem_try_alloc_range(low, high, 3 * PMEM_PAGESIZE, 4 * PMEM_PAGESIZE)
          == low + 4 * PMEM_PAGESIZE);
    CHECK(pmem_try_alloc_range(low, low + 3 * PMEM_PAGESIZE,
                               3 * PMEM_PAGESIZE, PMEM_PAGESIZE) == 0);
    CHECK(pmem_try_alloc_range(low, low + 3 * PMEM_PAGESIZE,
                               2 * PMEM_PAGESIZE, PMEM_PAGESIZE) == low);
    CHECK(pmem_try_alloc_range(low, high, 2 * PMEM_PAGESIZE, PMEM_PAGESIZE) == 0);

    pmem_add(0, 4 * PMEM_PAGESIZE);
    CHECK(pmem_try_alloc_range(0, 4 * PMEM_PAGESIZE, PMEM_PAGESIZE, PMEM_PAGESIZE)
          == PMEM_PAGESIZE);
    pmem_add(0x20000000, PMEM_PAGESIZE + 1);
    CHECK(pmem_try_alloc_range(0x20001000, 0x20002000, PMEM_PAGESIZE, PMEM_PAGESIZE) == 0);
    CHECK(pmem_try_alloc_range(0x20000000, 0x20002000, PMEM_PAGESIZE, PMEM_PAGESIZE)
          == 0x20000000);
    CHECK(!lock_error && !lock_depth && !interrupt_depth);

    intr_disable();
    CHECK(pmem_try_alloc_range(low, high, PMEM_PAGESIZE, PMEM_PAGESIZE)
          == low + 3 * PMEM_PAGESIZE);
    CHECK(interrupt_depth == 1 && !lock_depth && !lock_error);
    intr_enable(true);
    CHECK(interrupts_enabled);
    interrupts_enabled = false;
    CHECK(pmem_info().free_pages > 0);
    CHECK(!interrupts_enabled && !interrupt_depth && !lock_depth && !lock_error);
    return 0;
}

static int test_low_memory_reservation(void) {
    populate_low_memory = true;
    pmem_init();
    CHECK(pmem_info().alloc_pages == 0xa0000 / PMEM_PAGESIZE);
    CHECK(pmem_info().free_pages == 32);
    CHECK(pmem_try_alloc_range(0, 0xa0000, PMEM_PAGESIZE, PMEM_PAGESIZE) == 0);
    CHECK(!pmem_claim_conventional(0));
    CHECK(!pmem_claim_conventional(PMEM_PAGESIZE));
    CHECK(pmem_claim_conventional(2 * PMEM_PAGESIZE));
    CHECK(!pmem_claim_conventional(2 * PMEM_PAGESIZE));
    CHECK(pmem_claim_conventional(0x9f000));
    CHECK(!pmem_claim_conventional(0xa0000));
    CHECK(!lock_error && !lock_depth && !interrupt_depth);
    return 0;
}

int main(void) {
    if(test_pmem() || test_aligned_alloc() || test_bounded_alloc() ||
       test_low_memory_reservation())
        return 1;
    printf("Host pmem tests passed\n");
    return 0;
}
