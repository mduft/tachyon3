/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "heap.h"

#define PATH_SEPERATOR "/"
#define PATH_CURDIR "."
#define PATH_PARENT ".."

/**
 * Describes a path in the VFS. The path is broken into components.
 * <p>
 * Note: path_t is <b>always</b> absolute.
 */
typedef struct {
    heap_t* heap;       /**< the heap to use for memory allocations */
    size_t count;     /**< the count of components of the path */
    char ** components; /**< the individual components of the path */
} path_t;

/**
 * Normalize an absolute path: collapse repeated separators and "." and
 * resolve "..", clamping at the root. No filesystem lookups are performed.
 *
 * @param path an <b>absolute</b> path to split.
 * @param heap the heap used for memory allocation, also in all
 *             subsequent operations related to this instance.
 * @return owned path, or NULL for a relative/NULL path or allocation failure.
 *         Release with path_destroy(); caller serializes access to the heap.
 */
path_t* path_create(char const* path, heap_t* heap);

/**
 * Joins the given path_t's components to form a string representation
 * of the denoted path.
 *
 * @param path the path to create a string representation for.
 * @return owned string on path->heap; root is "/". Free with heap_free().
 */
char* path_string(path_t* path);

/**
 * Release a path and its components using its original heap.
 * Accepts NULL. Caller owns the path and serializes access to its heap.
 */
void path_destroy(path_t* path);

/**
 * Copy components starting at first into a new absolute path.
 * The original remains caller-owned; the copy uses the original heap.
 * @return owned copy, or NULL for an invalid range or allocation failure.
 */
path_t* path_copy(path_t const* path, size_t first);

/**
 * Append one nonempty component (not ".", ".." or containing "/").
 * @return owned new path on the original heap, or NULL on error.
 */
path_t* path_child(path_t const* path, char const* name);
