/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "tachyon.h"
#include "uapi_abi.h"

#define BUNDLE_MAGIC 0x31425054u /**< Little-endian version 1 bundle signature. */
#define BUNDLE_VERSION 1u        /**< Supported bundle container version. */

/** Packed on-disk bundle header; offsets are relative to the bundle start. */
typedef struct {
    uint32_t magic;        /**< BUNDLE_MAGIC. */
    uint32_t version;      /**< Container version. */
    uint32_t abi;          /**< Required USER_ABI_VERSION. */
    uint32_t image_offset; /**< Offset of the embedded ELF image. */
    uint32_t image_size;   /**< Size of the embedded ELF image in bytes. */
    char name[32];         /**< Nonempty NUL-terminated bundle name. */
} PACKED bundle_header_t;

/** ELF64 header fields used by the static user-image loader. */
typedef struct {
    uint8_t ident[16];                                            /**< ELF identification bytes. */
    uint16_t type, machine;                                       /**< ELF type and target machine. */
    uint32_t version;                                             /**< ELF format version. */
    uint64_t entry, phoff, shoff;                                 /**< Entry address and table offsets. */
    uint32_t flags;                                               /**< Architecture-specific flags. */
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx; /**< Header and table dimensions. */
} PACKED elf_header_t;

/** Packed ELF64 program header describing a loadable segment. */
typedef struct {
    uint32_t type, flags;                            /**< Segment type and access flags. */
    uint64_t offset, vaddr, paddr, filesz, memsz, align; /**< Segment location, sizes and alignment. */
} PACKED elf_program_t;

/**
 * View of a validated ELF image. Pointers refer to the caller's bundle buffer;
 * the buffer must remain valid while the view is used.
 */
typedef struct {
    uint8_t const* data;     /**< First byte of the embedded ELF image. */
    size_t size;             /**< Image size in bytes. */
    elf_header_t const* elf; /**< ELF header within data. */
} app_image_t;

/**
 * Validate a bundle and its static x86-64 ELF load segments.
 *
 * Checks container and ABI versions, bounds, segment layout and flags, and an
 * executable entry point. The returned view borrows the input; no copy or
 * allocation is made.
 *
 * @param bundle    first byte of the bundle.
 * @param size      available bundle bytes.
 * @param image     receives a validated view on success; unchanged on failure.
 * @return          true if the bundle is loadable, false otherwise.
 */
bool app_image_validate(void const* bundle, size_t size, app_image_t* image);
