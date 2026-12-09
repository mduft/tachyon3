/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once
#include "tachyon.h"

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
