/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "tachyon.h"
#include "thread.h"

#ifdef TACHYON_TEST_BOOT

/**
 * Set while a scenario deliberately makes a user mode thread fault; thr_abort()
 * then does not report the failure to the test harness.
 */
extern volatile bool boottest_user_abort_expected;

/**
 * Creates the threads of the boot test scenario selected by the
 * '-boottest=<name>' kernel command line argument (default: basic).
 * Must be called right before the scheduler is started.
 */
void boottest_start(void);
void boottest_thread_reaped(thread_t const* thread);
void boottest_lifecycle(void);
void boottest_shutdown(void);

#endif
