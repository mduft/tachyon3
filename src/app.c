/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "app.h"
#include "image.h"
#include "rd_image.h"
#include "process.h"
#include "spc.h"
#include "pmem.h"
#include "vmem.h"
#include "vmem_mgmt.h"
#include "paging.h"
#include "mem.h"
#include "log.h"
#include "sched.h"

static bool app_load(spc_t space, app_image_t const* image) {
    elf_header_t const* elf = image->elf;
    for(size_t i = 0; i < elf->phnum; ++i) {
        elf_program_t const* p = (elf_program_t const*)(image->data + elf->phoff + i * sizeof(*p));
        if(p->type != 1)
            continue;
        uintptr_t end = p->vaddr + p->memsz;
        for(uintptr_t v = ALIGN_DN(p->vaddr, PAGE_SIZE_4K); v < end; v += PAGE_SIZE_4K) {
            phys_addr_t phys = pmem_alloc(PAGE_SIZE_4K, PAGE_SIZE_4K);
            if(!phys) {
                error("cannot allocate application page\n");
                return false;
            }
            void* page = vmem_mgmt_map(phys);
            memset(page, 0, PAGE_SIZE_4K);
            uintptr_t first = max(v, p->vaddr);
            uintptr_t last = min(v + PAGE_SIZE_4K, p->vaddr + p->filesz);
            if(last > first)
                memcpy((uint8_t*)page + first - v,
                       image->data + p->offset + first - p->vaddr, last - first);
            vmem_mgmt_unmap(page);
            if(!vmem_map(space, phys, (void*)v, PG_USER | ((p->flags & 2) ? PG_WRITABLE : 0))) {
                pmem_free(phys, PAGE_SIZE_4K);
                error("cannot map application page\n");
                return false;
            }
        }
    }
    return true;
}

thread_t* app_start(char const* bundle_name) {
    void const* bundle;
    size_t size;
    app_image_t image;
    if(!rd_find(bundle_name, &bundle, &size) || !app_image_validate(bundle, size, &image)) {
        error("application bundle '%s' missing or invalid\n", bundle_name);
        return NULL;
    }

    spc_t space = spc_new();
    if(!space)
        return NULL;
    process_t* process = prc_new(space, PrioNormal);
    if(!process) {
        spc_delete(space);
        return NULL;
    }
    if(!app_load(space, &image)) {
        prc_destroy(process);
        return NULL;
    }
    thread_t* thread = thr_create(process, (thread_start_t)(uintptr_t)image.elf->entry, IsolationUser);
    if(!thread) {
        error("cannot create application thread\n");
        prc_destroy(process);
        return NULL;
    }
    sched_add(thread);
    return thread;
}
