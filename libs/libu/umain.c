/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "libu.h"

static uapi_desc_t const* udesc;

extern int main(void);

void umain(uapi_desc_t const* uapi) {
    udesc = uapi;
    (void)main();
}

uapi_desc_t const* udesc_get(void) {
    return udesc;
}

void ulog(char const* message) {
    udesc->syscall(SysLog, Info, (uapi_word_t)message);
}

uapi_word_t uprocess_id(void) {
    return udesc->syscall(SysProcessId, 0, 0);
}

uapi_word_t uuptime(void) {
    return udesc->syscall(SysUptime, 0, 0);
}
