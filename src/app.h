/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once
#include "thread.h"

/**
 * Load and schedule a ramdisk bundle with log and uptime service grants.
 *
 * This is a trusted kernel launch path; it does not grant the process
 * service. The process and thread are owned by the kernel lifecycle.
 *
 * @param bundle_name   NUL-terminated ramdisk entry name.
 * @return              initial thread, or NULL if the bundle cannot be started.
 */
thread_t* app_start(char const* bundle_name);

/**
 * Load and schedule the trusted initial bundle.
 *
 * The initial process receives log, uptime, and process service grants.
 * Its later decisions about other processes remain in user space.
 *
 * @param bundle_name   NUL-terminated ramdisk entry name.
 * @return              initial thread, or NULL if the bundle cannot be started.
 */
thread_t* app_start_init(char const* bundle_name);
