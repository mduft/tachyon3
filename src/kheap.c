/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "kheap.h"
#include "mem.h"
#include "intr.h"
#include "spl.h"

#include <spc.h>
#include <log.h>
#include "paging.h"

heap_t kheap;
static spinlock_t kheap_lock;

void kheap_init() {
    memset(&kheap, 0, sizeof(heap_t));
    spl_init(&kheap_lock);

    kheap.start = KHEAP_START;
    kheap.end = KHEAP_END;
    kheap.space = spc_current();
    kheap.pg_fl = (PG_GLOBAL | PG_WRITABLE);

    if(!heap_init(&kheap))
        fatal("cannot initialize kernel heap!\n");
}

static void kheap_enter(void) {
    intr_disable();
    spl_lock(&kheap_lock);
}

static void kheap_leave(void) {
    spl_unlock(&kheap_lock);
    intr_enable(true);
}

void* kheap_alloc(size_t bytes) {
    INTR_KERNEL_GUARD;
    kheap_enter();
    void* result = heap_alloc(&kheap, bytes);
    kheap_leave();
    return result;
}

void kheap_free(void* mem) {
    INTR_KERNEL_GUARD;
    kheap_enter();
    heap_free(&kheap, mem);
    kheap_leave();
}

void* kheap_realloc(void* mem, size_t bytes) {
    INTR_KERNEL_GUARD;
    kheap_enter();
    void* result = heap_realloc(&kheap, mem, bytes);
    kheap_leave();
    return result;
}

