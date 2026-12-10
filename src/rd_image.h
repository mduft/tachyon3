/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once
#include "tachyon.h"

/** Result of looking up a ramdisk entry by index. */
typedef enum { RdEntryOk, RdEntryEnd, RdEntryInvalid } rd_entry_status_t;

/**
 * Get a file name by zero-based index in image order.
 * Validates entries up to the requested index; never allocates or retains state.
 *
 * @param data image bytes, unchanged for the duration of the call.
 * @param length available image bytes.
 * @param index zero-based file index.
 * @param name receives a borrowed NUL-terminated name on RdEntryOk only;
 *             valid while the image remains mapped and unchanged.
 * @return RdEntryOk, RdEntryEnd past the last file, or RdEntryInvalid for
 *         an unavailable or malformed image or invalid output pointer.
 */
rd_entry_status_t rd_image_entry(void const* data, size_t length, size_t index,
                                  char const** name);

/**
 * Find a named entry in a bounded ramdisk image.
 *
 * The returned file is a borrowed pointer into data; it remains valid only
 * while the image remains mapped and unchanged. Entries encountered during
 * the search are checked for valid headers, names, and bounds.
 *
 * @param data      first byte of the ramdisk image.
 * @param length    available image bytes.
 * @param name      NUL-terminated entry name.
 * @param file      receives the entry data pointer on success.
 * @param file_size receives the entry size on success.
 * @return          true if found, false for a missing entry or invalid image.
 */
bool rd_image_find(void const* data, size_t length, char const* name,
                   void const** file, size_t* file_size);

/**
 * Find an entry in the initial ramdisk discovered during VFS initialization.
 *
 * @param name      NUL-terminated entry name.
 * @param file      receives a borrowed entry data pointer on success.
 * @param size      receives the entry size on success.
 * @return          true if found, false if unavailable, missing, or invalid.
 */
bool rd_find(char const* name, void const** file, size_t* size);

/**
 * Validate and mount the initial flat, read-only ramdisk at /rd.
 * Call once under kernel ownership before starting applications.
 * The image is borrowed and must remain mapped and immutable for kernel life.
 * @return true on success, false for an invalid image, duplicate mount,
 *         a previous successful call, or allocation failure.
 */
bool rd_mount(void const* data, size_t length);
