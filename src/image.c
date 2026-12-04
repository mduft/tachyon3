/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */

#include "image.h"
#include "paging.h"

static bool fits(uint64_t offset, uint64_t length, size_t size) {
    return offset <= size && length <= size - offset;
}

bool app_image_validate(void const* bundle, size_t size, app_image_t* image) {
    if(!bundle || !image || size < sizeof(bundle_header_t))
        return false;
    bundle_header_t const* hdr = bundle;
    if(hdr->magic != BUNDLE_MAGIC || hdr->version != BUNDLE_VERSION ||
       hdr->abi != USER_ABI_VERSION || hdr->image_offset < sizeof(*hdr) ||
       !fits(hdr->image_offset, hdr->image_size, size))
        return false;
    bool terminated = false;
    for(size_t i = 0; i < sizeof(hdr->name); ++i)
        if(!hdr->name[i]) { terminated = true; break; }
    if(!terminated || !hdr->name[0] || hdr->image_size < sizeof(elf_header_t))
        return false;

    uint8_t const* data = (uint8_t const*)bundle + hdr->image_offset;
    elf_header_t const* elf = (elf_header_t const*)data;
    if(elf->ident[0] != 0x7f || elf->ident[1] != 'E' || elf->ident[2] != 'L' ||
       elf->ident[3] != 'F' || elf->ident[4] != 2 || elf->ident[5] != 1 ||
       elf->ident[6] != 1 || elf->type != 2 || elf->machine != 62 ||
       elf->version != 1 || elf->ehsize != sizeof(*elf) ||
       elf->phentsize != sizeof(elf_program_t) || !elf->phnum ||
       !fits(elf->phoff, (uint64_t)elf->phnum * sizeof(elf_program_t), hdr->image_size))
        return false;

    bool entry_valid = false;
    for(size_t i = 0; i < elf->phnum; ++i) {
        elf_program_t const* p = (elf_program_t const*)(data + elf->phoff + i * sizeof(*p));
        if(p->type == 0)
            continue;
        if(p->type != 1 || !p->memsz || p->filesz > p->memsz ||
           !fits(p->offset, p->filesz, hdr->image_size) ||
           p->vaddr < APP_IMAGE_START || p->vaddr >= APP_IMAGE_END ||
           p->memsz > APP_IMAGE_END - p->vaddr ||
           (p->offset % PAGE_SIZE_4K) != (p->vaddr % PAGE_SIZE_4K) ||
           (p->flags & ~7u) || !(p->flags & 4u) || (p->flags & 3u) == 3u ||
           (p->align > 1 && ((p->align & (p->align - 1)) ||
                             p->offset % p->align != p->vaddr % p->align)))
            return false;
        uint64_t start = ALIGN_DN(p->vaddr, PAGE_SIZE_4K);
        uint64_t end = ALIGN_UP(p->vaddr + p->memsz, PAGE_SIZE_4K);
        for(size_t j = 0; j < i; ++j) {
            elf_program_t const* q = (elf_program_t const*)(data + elf->phoff + j * sizeof(*q));
            if(q->type == 1 && start < ALIGN_UP(q->vaddr + q->memsz, PAGE_SIZE_4K) &&
               ALIGN_DN(q->vaddr, PAGE_SIZE_4K) < end)
                return false;
        }
        if((p->flags & 1u) && elf->entry >= p->vaddr && elf->entry - p->vaddr < p->memsz)
            entry_valid = true;
    }
    if(!entry_valid)
        return false;
    image->data = data;
    image->size = hdr->image_size;
    image->elf = elf;
    return true;
}
