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

extern void* malloc(__SIZE_TYPE__ size);
extern void free(void* ptr);
extern int printf(char const* format, ...);
extern void exit(int status);


heap_t kheap;

void* heap_alloc(heap_t* heap, size_t size) { return malloc(size); }
void heap_free(heap_t* heap, void* ptr) { free(ptr); }
void* kheap_alloc(size_t size) { return heap_alloc(&kheap, size); }
void kheap_free(void* ptr) { heap_free(&kheap, ptr); }
void kheap_init() {}
void spl_init(spinlock_t* lock) {}
void spl_lock(spinlock_t* lock) {}
void spl_unlock(spinlock_t* lock) {}
void extp_iterate(char const* tag, extp_iterator_func_t callback) {}
spc_t spc_current() { return 1; }
uint64_t systime() { return 0; }

phys_addr_t vmem_resolve(spc_t spc, void* virt) {
    /* pmem adds the offset into the 2M page itself, so only return the page base. */
    return (uintptr_t)virt - ((uintptr_t)virt & (PAGE_SIZE_2M - 1));
}

void log_write(log_level_t level, char const* format, ...) {}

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

int main(void) {
    if(test_pmem() || test_aligned_alloc())
        return 1;
    printf("Host pmem tests passed\n");
    return 0;
}
