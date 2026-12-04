/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once
#include "tachyon.h"

bool rd_image_find(void const* data, size_t length, char const* name,
                   void const** file, size_t* file_size);
bool rd_find(char const* name, void const** file, size_t* size);
