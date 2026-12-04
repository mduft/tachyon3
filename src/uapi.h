/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "thread.h"
#include "syscall.h"

/**
 * Delegates a system call from the userspace to the
 * kernel. How this is done depends on the impl.
 *
 * @param call      the system call to execute.
 * @param param0    first param (depends on call)
 * @param param1    second param (depends on call)
 * @return          depends on call
 */
uintptr_t uapi_sysc_call(syscall_t call, uintptr_t param0, uintptr_t param1);

/**
 * Thread startup trampoline, mapped to user space.
 * Must clean up the thread after it returns.
 *
 * This is also used for kernel mode threads!
 *
 * @param entry  the threads entry point to call.
 */
void uapi_thr_trampoline(thread_start_t entry);

/**
 * Initializes the global mappings required for the userspace
 * API to appear in every address space.
 */
void uapi_init();
