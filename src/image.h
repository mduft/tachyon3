/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "tachyon.h"
#include "uapi_abi.h"

#define BUNDLE_MAGIC 0x31425054u
#define BUNDLE_VERSION 1u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t abi;
    uint32_t image_offset;
    uint32_t image_size;
    char name[32];
} PACKED bundle_header_t;

typedef struct {
    uint8_t ident[16];
    uint16_t type, machine;
    uint32_t version;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
} PACKED elf_header_t;

typedef struct {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
} PACKED elf_program_t;

typedef struct {
    uint8_t const* data;
    size_t size;
    elf_header_t const* elf;
} app_image_t;

bool app_image_validate(void const* bundle, size_t size, app_image_t* image);
