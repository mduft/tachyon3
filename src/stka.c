/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "stka.h"
#include "kheap.h"
#include "pmem.h"
#include "log.h"
#include "vmem.h"
#include "vmem_mgmt.h"
#include "mem.h"
#include "intr.h"

/** initial size of new stacks */
#define STK_INITSIZE    (STK_PAGESIZE * 2)

/** fixed stack size (kernel interrupt stacks) */
#define STK_FIXEDSIZE   (STK_PAGESIZE * 4)

/** size of reserved "guard" space into which the stack may grow. */
#define STK_GUARDSIZE   (STK_PAGESIZE * 256)

stack_allocator_t* stka_new(stack_allocator_desc_t* desc) {
    INTR_KERNEL_GUARD;
    stack_allocator_t* allocator = kheap_alloc(sizeof(stack_allocator_t));
    if(!allocator)
        return NULL;

    allocator->desc = *desc;
    allocator->next_stk = allocator->desc.top;
    allocator->stacks = list_new();
    if(!allocator->stacks) {
        kheap_free(allocator);
        return NULL;
    }

    trace("new stack allocator, starting at %p\n", allocator->desc.top);

    spl_init(&allocator->lock);

    return allocator;
}

stack_allocator_t* stka_delete(stack_allocator_t* allocator) {
    INTR_KERNEL_GUARD;
    spl_lock(&allocator->lock);

    if(allocator->stacks) {
        list_node_t* node = list_begin(allocator->stacks);

        while(node) {
            list_node_t* next = node->next;
            stka_free(allocator, (stack_t*)node->data);
            node = next;
        }

        list_delete(allocator->stacks);
    }

    spl_unlock(&allocator->lock);
    kheap_free(allocator);
    return NULL;
}

static bool stka_grow(stack_allocator_t* allocator, stack_t* stack, uintptr_t amount) {
    if(amount % STK_PAGESIZE != 0) {
        error("stack growth amount not divisable by page size!\n");
        return false;
    }

    if((stack->mapped - amount) < stack->guard) {
        error("cannot grow stack - maximum size exceeded\n");
        return false;
    }

    uintptr_t mapped_end = stack->mapped - amount;
    for(uintptr_t i = stack->mapped - amount; i < stack->mapped; i += STK_PAGESIZE) {
        phys_addr_t phys = pmem_alloc(STK_PAGESIZE, sizeof(uintptr_t));

        if(!phys)
            goto fail;
        void* page = vmem_mgmt_map(phys);
        memset(page, 0, STK_PAGESIZE);
        vmem_mgmt_unmap(page);
        if(!vmem_map(allocator->desc.space, phys,
                (void*)(i), allocator->desc.pg_fl)) {
            error("cannot map page for new stack!\n");
            pmem_free(phys, STK_PAGESIZE);
            goto fail;
        }

        if(allocator->desc.global)
            vmem_mgmt_add_global_mapping(phys, (void*)i, allocator->desc.pg_fl);

        mapped_end = i + STK_PAGESIZE;
    }

    stack->mapped -= amount;
    return true;

fail:
    for(uintptr_t i = stack->mapped - amount; i < mapped_end; i += STK_PAGESIZE) {
        if(allocator->desc.global && !vmem_mgmt_remove_global_mapping((void*)i))
            fatal("cannot remove global stack mapping\n");
        phys_addr_t phys = vmem_unmap(allocator->desc.space, (void*)i);
        if(phys)
            pmem_free(phys, STK_PAGESIZE);
    }
    return false;
}

stack_t* stka_alloc(stack_allocator_t* allocator) {
    INTR_KERNEL_GUARD;
    spl_lock(&allocator->lock);

    // ATTENTION: since we're allocating stacks: this all works
    //            top to bottom!
    if(allocator->next_stk <= allocator->desc.bottom || 
        (allocator->next_stk - STK_INITSIZE) < allocator->desc.bottom) {
        error("cannot allocate new stack! out of stack space!\n");
        spl_unlock(&allocator->lock);
        return NULL;
    }

    stack_t* stack = kheap_alloc(sizeof(stack_t));
    if(!stack) {
        spl_unlock(&allocator->lock);
        return NULL;
    }
    memset(stack, 0, sizeof(stack_t));

    stack->top = allocator->next_stk;
    stack->mapped = stack->top;
    stack->guard = stack->top - (allocator->desc.fixed ? STK_FIXEDSIZE : STK_GUARDSIZE);
    if(!stka_grow(allocator, stack, (allocator->desc.fixed ? STK_FIXEDSIZE : STK_INITSIZE))) {
        kheap_free(stack);
        spl_unlock(&allocator->lock);
        return NULL;
    }

    // leave an additional page room for the next stack, so a stack overflow
    // does not doom another thread, but rather causes a page fault.
    allocator->next_stk = stack->guard - (STK_PAGESIZE);

    trace("allocated new stack at %p (%d bytes comm, %d bytes res)\n", stack->top, stack->top - stack->mapped, stack->top - stack->guard);

    list_add(allocator->stacks, stack);

    spl_unlock(&allocator->lock);

    return stack;
}

void stka_free(stack_allocator_t* allocator, stack_t* stack) {
    INTR_KERNEL_GUARD;
    for(uintptr_t m = stack->mapped; m < stack->top; m += STK_PAGESIZE) {
        if(allocator->desc.global && !vmem_mgmt_remove_global_mapping((void*)m))
            fatal("cannot remove global stack mapping\n");
        phys_addr_t p = vmem_unmap(allocator->desc.space, (void*)m);

        if(p) {
            pmem_free(p, STK_PAGESIZE);
        }

    }

    list_remove(allocator->stacks, stack);

    kheap_free(stack);
}

bool stka_pgflt(stack_allocator_t* allocator, stack_t* stack, uintptr_t fault) {
    INTR_KERNEL_GUARD;
    if(fault <= stack->guard || fault >= stack->top)
        return false;

    size_t amount = ALIGN_UP(stack->mapped - fault, STK_PAGESIZE);

    return stka_grow(allocator, stack, amount);
}
