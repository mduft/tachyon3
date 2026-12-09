/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "pmem.h"
#include "bmap.h"
#include "log.h"
#include "extp.h"
#include "kheap.h"
#include "vmem.h"
#include "spl.h"
#include "ldsym.h"
#include "spc.h"
#include "paging.h"
#include "intr.h"
#include "mem.h"

#define PMEM_FDEG       80
#define PMEM_PAGES(len) (ALIGN_UP(len, PMEM_PAGESIZE) / PMEM_PAGESIZE)
#define PMEM_CONVENTIONAL_END 0xA0000
#define PMEM_CONVENTIONAL_PAGES (PMEM_CONVENTIONAL_END / PMEM_PAGESIZE)

#define PMEM_TO_REGBIT(r, a)    ((ALIGN_DN(a, PMEM_PAGESIZE) - r->start) / PMEM_PAGESIZE)
#define PMEM_FROM_REGBIT(r, a)  (r->start + ((a) * PMEM_PAGESIZE))

/**
 * Each of those descriptors is searched from a list.
 * The bitmaps filling degree determines whether the
 * region is to be searched in the normal allocation
 * path. If memory runs low, all regions are searched.
 */
typedef struct __tag_pmem_region {
    bitmap_t* bmap;     /**< the bitmap denoting page level allocation */
    phys_addr_t start;  /**< the lowest page's address managed by this region */
    size_t length;      /**< the length in bytes of this region */
    struct __tag_pmem_region* next; /**< the next region in the list */
} pmem_region_t;

static bool pmem_reserve_impl(phys_addr_t addr, size_t length, bool strict);

/** This defines the struct to hold the initial memory region */
static pmem_region_t first_region;

/** This is the head of the region list */
static pmem_region_t* pmem_region_head;

/** This is the tail of the region list */
static pmem_region_t* pmem_region_tail;

/** The global lock across all cpus */
static spinlock_t pmem_lock;
static bool conventional_free[PMEM_CONVENTIONAL_PAGES];

static bool pmem_enter(void) {
    bool enabled = intr_state();
    intr_disable();
    spl_lock(&pmem_lock);
    return enabled;
}

static void pmem_leave(bool enabled) {
    spl_unlock(&pmem_lock);
    intr_enable(enabled);
}

/** 
 * This bitmap holds the individual bits for each page of
 * bootstrap memory 
 */
static bitmap_t first_bmap;

/**
 * This represents the real storage for the bitmap above.
 * it can hold bits for up to 128K of physical memory, which
 * is the size of the initial physical storage in kernel
 *
 * @see init_phys
 */
static uintptr_t first_storage[1];

/**
 * This is reserved space for the initial storage of things to
 * not tamper reserved physical space accidently. This is currently
 * 32 * 4096K -> 128KB
 */
static char init_phys[PMEM_PAGESIZE * 32] ALIGNED(PMEM_PAGESIZE);

/**
 * Checks whether a given adress lies within a region.
 *
 * @param reg   the region to check.
 * @param addr  the address to check.
 */
static inline bool pmem_reg_contains(pmem_region_t* reg, phys_addr_t addr) {
    return (addr >= reg->start && addr < (reg->start + reg->length));
}

static void pmem_snapshot_conventional(void) {
    memset(conventional_free, 0, sizeof(conventional_free));
    for(size_t i = 1; i < PMEM_CONVENTIONAL_PAGES; ++i) {
        phys_addr_t page = i * PMEM_PAGESIZE;
        bool present = false, used = false;
        for(pmem_region_t* reg = pmem_region_head; reg; reg = reg->next) {
            if(reg->start % PMEM_PAGESIZE || page < reg->start ||
               page - reg->start > reg->length ||
               reg->length - (page - reg->start) < PMEM_PAGESIZE)
                continue;
            size_t bit = (page - reg->start) / PMEM_PAGESIZE;
            present = true;
            if(bit >= reg->bmap->bits || bmap_get(reg->bmap, bit))
                used = true;
        }
        conventional_free[i] = present && !used;
    }
}

/**
 * Used to iterate over all extension points for the
 * physical memory regions. Each of those callbacks
 * can the in turn call pmem_add() to add more physical
 * memory regions.
 *
 * @param tag   "pmem.region" or "pmem.reserve"
 * @param cb    the callback
 * @param desc  ignored
 */
static void pmem_iterate_extp(char const* tag, extp_func_t cb, char const* desc) {
    if(cb) cb();
}

void pmem_init() {
    bmap_init(&first_bmap, first_storage, PMEM_PAGES(sizeof(init_phys)));

    first_region.bmap = &first_bmap;
    first_region.start = vmem_resolve(spc_current(), &init_phys) + ALIGN_RST((uintptr_t)&init_phys, PAGE_SIZE_2M);
    first_region.length = sizeof(init_phys);
    first_region.next = NULL;

    pmem_region_head = &first_region;
    pmem_region_tail = pmem_region_head;

    spl_init(&pmem_lock);

    /* here we are sufficiently initialized, so virtual memory
     * can allocate physical memory for the initial mappings,
     * required to get the kernel heap working. this in turn
     * enables us, to allocate more memory to add additional
     * regions to the physical memory. */
    kheap_init();

    /* create regions apart from the initial region so that all
     * available physical memory is know. This has to be done
     * prior to reserving physical memory, as reservation "only"
     * flips bits in available regions */
    extp_iterate(EXTP_PMEM_REGION, pmem_iterate_extp);

    /* Keep all conventional memory out of the general allocator, including
     * page zero and the last page below 0xa0000. Existing reservations
     * must not prevent the rest of the range from being protected. */
    pmem_snapshot_conventional();
    pmem_reserve_impl(0, PMEM_CONVENTIONAL_END, false);

    /* reserve the kernel's physical memory, so nobody
     * else tries to use it */
    /* non-strict: the bootstrap pool lives inside the kernel image but
     * has to stay allocatable, so it is skipped; it must not keep the
     * rest of the kernel's memory from being reserved either. */
    pmem_reserve_impl(0xA0000, (((size_t)&_core_lma_ebss) - 0xA0000), false);

    /* generic reservation of pmem regions /before/ kheap tampers
     * all of them (potentially) */
    extp_iterate(EXTP_PMEM_RESERVE, pmem_iterate_extp);

    /* some debugging information */
    pmem_region_t* current = pmem_region_head;
    while(current) {
        trace("pmem: %p - %p (%dKB)\n", current->start, 
            current->start + current->length, current->length / 1024);
        current = current->next;
    }
}

void pmem_add(phys_addr_t start, size_t length) {
    pmem_region_t* reg;
    
recheck:

    reg = pmem_region_head;
    while(reg) {
        if(start >= reg->start && start < (reg->start + reg->length)) {
            /* start within this region */
            if((start + length) <= (reg->start + reg->length)) {
                /* end withing this section, so completely with us already */
                return;
            }

            length -= (reg->start + reg->length) - start;
            start = reg->start + reg->length;
            goto recheck;
        }

        if((start + length) > reg->start && 
            (start + length) < (reg->start + reg->length)) 
        {
            /* end within this region */
            if(start >= reg->start) {
                /* start too, so no more left over. */
                return;
            }

            length = (reg->start - start);
            goto recheck;
        }

        reg = reg->next;
    }

    /* we have a checked region here, with correct start and end.
     * now allocate the required management structures, etc. */
    pmem_region_t* region = (pmem_region_t*)kheap_alloc(sizeof(pmem_region_t));
    bitmap_t* bmap = bmap_new(PMEM_PAGES(length));

    if(!region || !bmap) {
        error("not enough memory to allocate memory management structures!\n");

        if(region)  kheap_free(region);
        if(bmap)    kheap_free(bmap);

        return;
    }

    region->start = start;
    region->length = length;
    region->bmap = bmap;
    region->next = NULL;

    pmem_region_tail->next = region;
    pmem_region_tail = region;
}

/**
 * Helper to really allocate memory either with filling degree
 * hinting on or off. only used from the real pmem_alloc.
 *
 * @param[out] addr the allocated address if successfull
 * @param length    the block length to allocate
 * @param align     the minimum alignment for the block.
 * @param use_fdeg  whether to take filling degree into
 *                  account to speed up free region search.
 * @return          true on success, false on failure.
 */
static bool pmem_alloc_helper(phys_addr_t* addr, size_t length, off_t align, bool use_fdeg) {
    pmem_region_t* reg = pmem_region_head;

    while(reg) {
        bool enabled = pmem_enter();
        size_t fdeg = (use_fdeg ? bmap_fdeg(reg->bmap) : 0);

        /* make sure there is enough free room in the region to
         * fit the block to be allocated. */
        
        if(fdeg == 0 || ((reg->length * (100-fdeg))) > (length * 100)) {
            size_t idx;

            if(bmap_search(reg->bmap, &idx, 0, PMEM_PAGES(length), (align / PMEM_PAGESIZE), BMAP_SRCH_HINTED)) {
                if(bmap_fill(reg->bmap, 1, idx, idx + PMEM_PAGES(length))) {
                    *addr = PMEM_FROM_REGBIT(reg, idx);
                    pmem_leave(enabled);
                    return true;
                }
            }
        }

        pmem_leave(enabled);
        reg = reg->next;
    }

    return false;
}

phys_addr_t pmem_alloc(size_t length, off_t align) {
    phys_addr_t addr;

    if(pmem_alloc_helper(&addr, length, align, true))
        goto ok;

    if(pmem_alloc_helper(&addr, length, align, false))
        goto ok;

    fatal("out of physical memory\n");

  ok:
    return addr;
}

phys_addr_t pmem_try_alloc_range(phys_addr_t start, phys_addr_t end,
                                 size_t length, size_t alignment) {
    if(start >= end || start % PMEM_PAGESIZE || end % PMEM_PAGESIZE ||
       !length || length % PMEM_PAGESIZE || length > end - start ||
       alignment < PMEM_PAGESIZE || (alignment & (alignment - 1)))
        return 0;
    if(start == 0)
        start = PMEM_PAGESIZE;
    if(start >= end || length > end - start)
        return 0;

    bool enabled = pmem_enter();
    for(pmem_region_t* region = pmem_region_head; region; region = region->next) {
        size_t region_pages = region->length / PMEM_PAGESIZE;
        if(region->start % PMEM_PAGESIZE ||
           region_pages > ((phys_addr_t)-1 - region->start) / PMEM_PAGESIZE)
            continue;
        phys_addr_t region_end = region->start + region_pages * PMEM_PAGESIZE;
        phys_addr_t low = max(start, region->start);
        phys_addr_t high = min(end, region_end);
        if(low >= high || length > high - low ||
           low > (phys_addr_t)-1 - (alignment - 1))
            continue;
        phys_addr_t candidate = (low + alignment - 1) & ~(alignment - 1);
        while(candidate <= high - length) {
            size_t index = (candidate - region->start) / PMEM_PAGESIZE;
            size_t pages = length / PMEM_PAGESIZE;
            size_t i = 0;
            while(i < pages && !bmap_get(region->bmap, index + i))
                ++i;
            if(i == pages) {
                if(!bmap_fill(region->bmap, 1, index, index + pages))
                    fatal("invalid physical allocation range\n");
                pmem_leave(enabled);
                return candidate;
            }
            if(candidate > (phys_addr_t)-1 - alignment)
                break;
            candidate += alignment;
        }
    }
    pmem_leave(enabled);
    return 0;
}

bool pmem_claim_conventional(phys_addr_t page) {
    if(!page || page >= PMEM_CONVENTIONAL_END || page % PMEM_PAGESIZE)
        return false;
    bool enabled = pmem_enter();
    size_t index = page / PMEM_PAGESIZE;
    bool available = conventional_free[index];
    conventional_free[index] = false;
    pmem_leave(enabled);
    return available;
}

static bool pmem_reserve_impl(phys_addr_t addr, size_t length, bool strict) {
    register phys_addr_t top, cur;
    register bool checkPass = strict;

    if(ALIGN_RST(addr, PMEM_PAGESIZE) != 0) {
        fatal("misaligned physical address!\n");
    }

    debug("try to reserve physical memory at %p (length: %d bytes)\n", addr, length);

    bool enabled = pmem_enter();

next_pass:
    top = (addr + length);
    cur = addr;

    while(top > cur) {
        pmem_region_t* reg = pmem_region_head;

        while(reg) {
            if(pmem_reg_contains(reg, cur)) {
                register size_t idx = PMEM_TO_REGBIT(reg, cur);

                if(checkPass) {
                    if(bmap_get(reg->bmap, idx)) {
                        pmem_leave(enabled);
                        trace("region at %p already reserved\n", cur);
                        return false;
                    }
                } else if(strict || reg != &first_region) {
                    bmap_set(reg->bmap, idx, 1);
                }
            }

            reg = reg->next;
        }

        if(top - cur <= PMEM_PAGESIZE)
            break;
        cur += PMEM_PAGESIZE;
    }

    if(checkPass) {
        checkPass = false;
        goto next_pass;
    }

    pmem_leave(enabled);

    return true;
}

bool pmem_reserve(phys_addr_t addr, size_t length) {
    return pmem_reserve_impl(addr, length, true);
}

void pmem_free(phys_addr_t addr, size_t length) {
    bool enabled = pmem_enter();
    pmem_region_t* reg = pmem_region_head;

    while(reg) {
        if(pmem_reg_contains(reg, addr)) {
            /* free relative to the current region. */
            addr = PMEM_TO_REGBIT(reg, addr);
            bmap_fill(reg->bmap, 0, addr, addr + PMEM_PAGES(length));
            pmem_leave(enabled);
            return;
        }

        reg = reg->next;
    }

    pmem_leave(enabled);
    warn("cannot find physical region to free %p\n", addr);
}

pmem_info_t pmem_info() {
    bool enabled = pmem_enter();
    pmem_region_t* reg = pmem_region_head;
    pmem_info_t info = { 0, 0 };

    while(reg) {
        info.alloc_pages += reg->bmap->set_cnt;
        info.free_pages += reg->bmap->bits - reg->bmap->set_cnt;

        reg = reg->next;
    }

    pmem_leave(enabled);
    return info;
}
