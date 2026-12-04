/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include <string.h>

int8_t strncmp(char const *p, char const *q, size_t n) {
    register size_t i;

	for (i = 0; i < n; i++) {
		if (p[i] == q[i]) {
			if (p[i] == '\0') return 0;
			continue;
		}
		if (p[i] == '\0') return -1;
		if (q[i] == '\0') return 1;
		if (p[i] < q[i]) return -1;
		else return 1;
	}

	return 0;
}

int8_t strcmp(char const *p, char const *q) {
	register size_t i;

	for (i = 0;; i++) {
		if (p[i] == q[i]) {
			if (p[i] == '\0') return 0;
			continue;
		}
		if (p[i] == '\0') return -1;
		if (q[i] == '\0') return 1;
		if (p[i] < q[i]) return -1;
		else return 1;
	}
}

char* strncpy(char *s, char const *t, size_t n) {
    register size_t i;

	for (i = 0; t[i] != '\0' && i < n; i++) {
		s[i] = t[i];
	}
	for (; i < n; i++) {
		s[i] = '\0';
	}

	return s;
}

size_t strlen(char const *s) {
    register size_t i;

	for (i = 0; s[i]; i++);

	return i;
}

char const* strstr(char const *s, char const *p) {
    register size_t i;
    register size_t plen = strlen(p);

    for(i = 0; s[i]; ++i) {
        if(s[i] == p[0]) {
            if(strncmp(&s[i], p, plen) == 0) {
                return &s[i];
            }
        }
    }

    return NULL;
}

char const* strrstr(char const *s, char const *p) {
    register size_t slen = strlen(s);
    register size_t plen = strlen(p);

    if(plen > slen)
        return NULL;

    for(register size_t i = slen - plen + 1; i-- > 0; ) {
        if(strncmp(&s[i], p, plen) == 0) {
            return &s[i];
        }
    }

    return NULL;
}
