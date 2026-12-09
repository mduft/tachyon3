/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "tachyon.h"

#define PMEM_PAGESIZE   4096

typedef struct {
    size_t alloc_pages;
    size_t free_pages;
} pmem_info_t;

/**
 * Initializes the memory management. Since the three
 * memory management units in the kernel (pmem, vmem
 * and kheap) are tightly coupled, and initialization
 * if them relies on each other, this also calls
 * kheap_init() to bring up the whole memory subsystem.
 * (there is no vmem_init(), otherwise it would be called
 * from here or kheap_init() too).
 */
void pmem_init();

/**
 * Adds a new region of physical ram to the allocator.
 * The region must be contigous. If the regions extents
 * cross those of existing regions, it is shortened to
 * fit in the free area.
 * This is an initialization-only operation and must not run concurrently
 * with physical memory allocation or reservation.
 *
 * @param start     the beginning physical address.
 * @param length    the length of the region in bytes.
 */
void pmem_add(phys_addr_t start, size_t length);

/**
 * Allocates a contigous chunk of physical memory with
 * the given length and alignment. The minimum alignment
 * is currently 4096 bytes.
 * This should probably only be used in conjunktion with
 * the virtual memory management facilities.
 *
 * @param length    the number of bytes to allocate.
 * @param align     the minimum alignment of the block.
 * @return          the address of the allocated block if
 *                  successfull, 0 (zero) otherwise.
 */
phys_addr_t pmem_alloc(size_t length, off_t align);

/**
 * Try to allocate contiguous physical pages within a half-open range.
 *
 * The complete allocation must lie in one managed region and in
 * [start, end). This never returns address zero or aborts on exhaustion.
 * The allocator owns the pages until they are passed to pmem_free().
 * Allocation is serialized against other physical-page operations and is
 * safe to call with interrupts enabled or already disabled.
 * The caller must ensure firmware, bootloader and other owners have been
 * excluded from the managed free pages; this does not establish ownership.
 *
 * @param start     inclusive, page-aligned lower physical address.
 * @param end       exclusive, page-aligned upper physical address.
 * @param length    nonzero, page-multiple allocation size.
 * @param alignment power-of-two physical alignment, at least one page.
 * @return          allocated physical address, or zero for invalid arguments
 *                  or if no suitable free pages exist.
 */
phys_addr_t pmem_try_alloc_range(phys_addr_t start, phys_addr_t end,
                                 size_t length, size_t alignment);

/**
 * Claim one initially free conventional-memory page after the blanket
 * low-memory reservation. This only accounts for physical allocator usage
 * before that reservation; the caller must separately exclude firmware,
 * bootloader and real-mode users. A successful claim lasts for kernel life.
 *
 * @param page page-aligned physical address below 0xa0000, excluding zero.
 * @return true if the page was initially free and has not been claimed.
 */
bool pmem_claim_conventional(phys_addr_t page);

/**
 * Reserves the physical memory at the given location.
 * Fails if any of the pages in the given range have already
 * been allocated by somebody else.
 *
 * @attention Success does not mean, that the memory
 *            is actually physically available, but
 *            only means, that no pmem_alloc() call
 *            will ever return a block within the
 *            given range, regardless of how physical
 *            memory looks like. This is useful for
 *            reserving regions for memory mapped
 *            devices like the APIC, IOAPIC, etc.
 *
 * @param addr      the start of the region. if this is
 *                  not on a page boundary, it is aligned
 *                  down to the next lower page.
 * @param length    the length to reserve in bytes.
 * @return          true on success, false otherwise.
 */
bool pmem_reserve(phys_addr_t addr, size_t length);

/**
 * Frees a previously allocated block of physical memory.
 * Since the physical memory management does not track
 * allocations, the length needs to match the length given
 * to pmem_alloc!
 *
 * @param addr      the address of the block to free.
 * @param length    the length of the block.
 */
void pmem_free(phys_addr_t addr, size_t length);

/**
 * Gather information about physical memory usage
 *
 * @return  a filled pmem_info_t structure.
 */
pmem_info_t pmem_info();
