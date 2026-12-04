/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once
#include <uapi_abi.h>

uapi_desc_t const* udesc_get(void);
void ulog(char const* message);
