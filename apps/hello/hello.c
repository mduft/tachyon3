/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "libu.h"

static int zero_initialized;
static int initialized = 123;

static char* append(char* dst, char const* text) {
    while(*text)
        *dst++ = *text++;
    return dst;
}

static char* append_number(char* dst, uapi_word_t value) {
    char digits[20];
    unsigned int count = 0;
    do {
        digits[count++] = '0' + value % 10;
        value /= 10;
    } while(value);
    while(count)
        *dst++ = digits[--count];
    return dst;
}

int main(void) {
    if(zero_initialized != 0 || initialized != 123) {
        ulog("error: application data initialization failed\n");
        return 1;
    }

    uapi_word_t pid = uprocess_id();
    uapi_word_t next;
    if(uuptime(&next) != IpcOk)
        return 1;
    for(unsigned int i = 0; i < 4; ++i) {
        uapi_word_t now;
        for(;;) {
            if(uuptime(&now) != IpcOk)
                return 1;
            if(now >= next)
                break;
            for(unsigned int j = 0; j < 1000; ++j)
                asm volatile("pause");
        }
        char message[80];
        char* p = append(message, "hello pid=");
        p = append_number(p, pid);
        p = append(p, " uptime=");
        p = append_number(p, now);
        p = append(p, "us\n");
        *p = 0;
        if(ulog(message) != IpcOk)
            return 1;
        next = now + 1000000;
    }
    return 0;
}
