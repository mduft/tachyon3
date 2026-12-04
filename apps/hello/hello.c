/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "libu.h"

static int zero_initialized;
static int initialized = 123;

int main(void) {
    if(zero_initialized == 0 && initialized == 123) {
        ulog("TACHYON_TEST_BUNDLE_APP\n");
        ulog("TACHYON_TEST_FORMAT_%s\n");
    } else
        ulog("error: application data initialization failed\n");
    return 0;
}
