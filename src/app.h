/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once
#include "thread.h"

struct _tag_process_t;

/**
 * Record a process's destruction and discard its outstanding child records.
 * Called under kernel serialization before the process descriptor is freed.
 *
 * @param process process being destroyed.
 */
void app_process_destroy(struct _tag_process_t* process);

/**
 * Load and schedule a VFS bundle with log and uptime service grants.
 *
 * This is a trusted kernel launch path; it does not grant the process
 * service. The process and thread are owned by the kernel lifecycle.
 *
 * @param bundle_name   NUL-terminated absolute VFS path or a name relative to
 *                      /rd, at most IPC_NAME_MAX bytes.
 * @return              initial thread, or NULL if the bundle cannot be started.
 */
thread_t* app_start(char const* bundle_name);

/**
 * Load and schedule the trusted initial bundle.
 *
 * The initial process receives log, uptime, process, console, power and VFS grants.
 * Its later decisions about other processes remain in user space.
 *
 * @param bundle_name   absolute VFS path or name relative to /rd, at most
 *                      IPC_NAME_MAX bytes.
 * @return              initial thread, or NULL if the bundle cannot be started.
 */
thread_t* app_start_init(char const* bundle_name);
