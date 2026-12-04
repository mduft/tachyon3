/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once

#define USER_ABI_VERSION 1u

typedef unsigned long long uapi_word_t;

typedef enum {
    SysSchedule,
    SysYield,
    SysThrExit,
    SysLog,
    SysProcessId,
    SysUptime,
} syscall_t;

typedef enum {
    Fatal = 0,
    Error,
    Warning,
    Info,
    Debug,
    Trace,
} log_level_t;

typedef struct _tag_uapi_desc_t {
    uapi_word_t (*syscall)(syscall_t, uapi_word_t, uapi_word_t);
} uapi_desc_t;
