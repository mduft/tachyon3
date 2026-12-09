/* copyright (c) 2010 by markus duft <markus.duft@ssi-schaefer.com>
 * this file is part of the 'tachyon' operating system. */

#pragma once

#include "tachyon.h"
#include "pmem.h"
#include "rd.h"

/**
 * Find and globally map the initial RAM disk from the Multiboot modules.
 *
 * @param length    receives the module's size in bytes, or zero if not found.
 * @return          mapped RAM disk header, or NULL if no disk was found.
 */
rd_header_t* mboot_find_rd(size_t* length);
