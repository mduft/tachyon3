/* copyright (c) 2011 by markus duft <markus.duft@ssi-schaefer.com>
 * this file is part of the 'tachyon' operating system. */

#include "tss.h"
#include "dyngdt.h"

#include <kheap.h>
#include <mem.h>
#include <stka.h>
#include <spc.h>
#include <log.h>

#include "gdt.h"
#include "paging.h"
#include "vmem.h"
#include "vmem_mgmt.h"

stack_allocator_t* kstack_allocator = NULL;

void tss_init() {
    // TODO: move this somewhere more useful
    if(kstack_allocator == NULL) {
        stack_allocator_desc_t desc = {
            .top = KSHEAP_END,
            .bottom = KSHEAP_START,
            .space = spc_current(),
            .pg_fl = (PG_WRITABLE),
            .fixed = true,
            .global = true
        };

        kstack_allocator = stka_new(&desc);

        if(!kstack_allocator)
            fatal("failed to create kernel stack allocator\n");
    }

    tss_t* tss = kheap_alloc(sizeof(tss_t));
    if(!tss)
        fatal("failed to allocate TSS\n");
    memset(tss, 0, sizeof(tss_t));
    tss->iobm_off = sizeof(*tss);

    /* allocate IST stacks, ring stacks...
     * the stack descriptor is currently discarded, as we never want/need
     * to free those stacks again... maybe in the future? cpu hotplug? */
    stack_t* fstk = stka_alloc(kstack_allocator);
    if(!fstk)
        fatal("failed to allocate fault stack\n");
    tss->ist[IST_FAULT_STACK] = fstk->top;
    info("IST fault stack at %p - %p\n", fstk->mapped, fstk->top);

    stack_t* sstk = stka_alloc(kstack_allocator);
    if(!sstk)
        fatal("failed to allocate system call stack\n");
    tss->ist[IST_SYSC_STACK] = sstk->top;
    info("IST system call stack at %p - %p\n", sstk->mapped, sstk->top);

    stack_t* lstk = stka_alloc(kstack_allocator);
    if(!lstk)
        fatal("failed to allocate low-level interrupt stack\n");
    tss->ist[IST_LLHW_STACK] = lstk->top;
    info("IST low-level stack at %p - %p\n", lstk->mapped, lstk->top);

    dyngdt_set(GDT_KTSS, (uintptr_t)tss, sizeof(tss_t) - 1, GDT_TYPE_TSS, RING_USERSPACE, true, true);
}
