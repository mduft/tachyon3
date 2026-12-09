/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "tachyon.h"
#include "heap.h"

#define kheap_state()       kheap.state

/**
 * Allocate from the shared kernel heap.
 *
 * Operations are serialized and cannot be interrupted on the local CPU.
 *
 * @param bytes number of bytes to allocate.
 * @return      allocated block, or NULL on failure.
 */
void* kheap_alloc(size_t bytes);

/**
 * Free a block allocated from the shared kernel heap.
 *
 * @param mem allocated block to release.
 */
void kheap_free(void* mem);

/**
 * Resize a shared kernel heap block.
 *
 * @param mem   allocated block, or NULL to allocate a new one.
 * @param bytes requested size.
 * @return      resized block, or NULL on failure; mem remains valid on failure.
 */
void* kheap_realloc(void* mem, size_t bytes);

/**
 * The actual kernel heap.
 */
extern heap_t kheap;

/**
 * Initializes the kernels internal heap.
 */
void kheap_init();

