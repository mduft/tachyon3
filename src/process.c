/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "process.h"
#include "vfs.h"

#include "kheap.h"
#include "mem.h"
#include "spc.h"
#include "log.h"
#include "list.h"
#include "spl.h"
#include "heap.h"
#include "ipc.h"
#include "intr.h"
#include "sched.h"
#include "app.h"

#include <paging.h>

/**
 * The kernel process.
 */
process_t* core;

// TODO: just a workaround - need some manager for pids.
static pid_t current = 0;
/* The kernel process is included. The high bit closes creation during shutdown. */
#define PRC_SHUTDOWN (1ULL << 63)
static size_t process_count;
static bool shutdown_enabled;

static bool prc_reserve(void) {
    size_t count = __atomic_load_n(&process_count, __ATOMIC_SEQ_CST);
    for(;;) {
        if((count & PRC_SHUTDOWN) || count == PRC_SHUTDOWN - 1)
            return false;
        if(__atomic_compare_exchange_n(&process_count, &count, count + 1, false,
                                      __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
            return true;
    }
}

void prc_enable_shutdown(void) {
    __atomic_store_n(&shutdown_enabled, true, __ATOMIC_SEQ_CST);
}

bool prc_begin_shutdown(void) {
    if(!__atomic_load_n(&shutdown_enabled, __ATOMIC_SEQ_CST))
        return false;
    size_t expected = 1;
    return __atomic_compare_exchange_n(&process_count, &expected, PRC_SHUTDOWN | 1,
                                       false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

size_t prc_user_count(void) {
    size_t count = __atomic_load_n(&process_count, __ATOMIC_SEQ_CST) & ~PRC_SHUTDOWN;
    return count ? count - 1 : 0;
}

bool prc_wait_others(void) {
    if(intr_state())
        fatal("process wait requires interrupts disabled\n");
    if(prc_user_count() <= 1)
        return false;
    sched_wait(thr_current(), (uintptr_t)&process_count);
    return true;
}

process_t* prc_new(spc_t space, priority_t priority) {
    INTR_KERNEL_GUARD;
    if(!prc_reserve()) {
        error("cannot create process during shutdown\n");
        return NULL;
    }
    process_t* prc = kheap_alloc(sizeof(process_t));
    spc_t old = 0;

    if(!prc) {
        goto fail;
    }

    memset(prc, 0, sizeof(process_t));
    prc->space = space;

    if(!prc->space) {
        goto fail;
    }

    prc->threads = list_new();

    if(!prc->threads) {
        goto fail;
    }

    // ATTENTION: a rather lengthy operation (but should be ok for
    // process creation): To be able to initialize the heap, the
    // address space of the process must be activated. It is then
    // deactivated again.
    old = spc_current();
    spc_switch(prc->space);

    prc->heap.start = PHEAP_START;
    prc->heap.end = PHEAP_END;
    prc->heap.space = prc->space;
    // TODO: see above - swap to correct location.
    prc->heap.pg_fl = (PG_WRITABLE | PG_USER);
    
    if(!heap_init(&prc->heap)) {
        goto fail;
    }

    stack_allocator_desc_t desc = {
        .top = SHEAP_END,
        .bottom = SHEAP_START,
        .space = prc->space,
        // TODO: see above - swap to correct location.
        // TODO: no execute on stack...?
        .pg_fl = (PG_WRITABLE | PG_USER),
        .fixed = false,
        .global = false
    };

    prc->stka = stka_new(&desc);

    if(!prc->stka) {
        goto fail;
    }

    prc->priority = priority;
    prc->id = __atomic_fetch_add(&current, 1, __ATOMIC_SEQ_CST);

    // switch back to the previous address space.
    spc_switch(old);

    spl_init(&prc->lock);

    return prc;

fail:
    if(old)
        spc_switch(old);
    if(prc) {
        if(prc->stka)
            stka_delete(prc->stka);
        if(prc->heap.state.valid)
            heap_delete(&prc->heap);
        if(prc->threads)
            list_delete(prc->threads);
        
        kheap_free(prc);
    }

    error("failed to create process!\n");
    intr_disable();
    __atomic_sub_fetch(&process_count, 1, __ATOMIC_SEQ_CST);
    sched_wake((uintptr_t)&process_count);
    intr_enable(true);

    return NULL;
}

process_t* prc_destroy(process_t* prc) {
    INTR_KERNEL_GUARD;
    if(!prc)
        return NULL;
    if(prc == core || prc->space == spc_current() || prc->scheduled)
        fatal("cannot destroy active or kernel process\n");

    spl_lock(&prc->lock);

    if(list_size(prc->threads) > 0)
        fatal("trying to destroy process with threads!\n");

    vfs_process_destroy(prc);
    app_process_destroy(prc);
    ipc_process_destroy(prc);
    stka_delete(prc->stka);
    heap_delete(&prc->heap);

    spc_delete(prc->space);
    list_delete(prc->threads);
    spl_unlock(&prc->lock);
    kheap_free(prc);
    intr_disable();
    __atomic_sub_fetch(&process_count, 1, __ATOMIC_SEQ_CST);
    sched_wake((uintptr_t)&process_count);
    intr_enable(true);

    return NULL;
}

tid_t prc_next_tid(process_t* prc) {
    INTR_KERNEL_GUARD;
    spl_lock(&prc->lock);
    tid_t ret = prc->ctid++;
    spl_unlock(&prc->lock);

    return ret;
}

void prc_add_thread(process_t* prc, thread_t* thr) {
    INTR_KERNEL_GUARD;
    spl_lock(&prc->lock);
    list_add(prc->threads, thr);
    spl_unlock(&prc->lock);
}

void prc_remove_thread(process_t* prc, thread_t* thr) {
    INTR_KERNEL_GUARD;
    spl_lock(&prc->lock);
    list_remove(prc->threads, thr);
    spl_unlock(&prc->lock);
}
