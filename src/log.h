/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "tachyon.h"
#include "systime.h"
#include "uapi_abi.h"

/**
 * The actual type for the extension point callback.
 *
 * @param msg   the formatted message to write.
 */
typedef void (*log_writer_t)(char const* msg);

/**
 * Just a small wrapper macro, which adds a terminating NULL on the
 * way to log_write(), as otherwise calling the following macros
 * with just a format string, and without parameters, would result
 * in a compile error.
 */
#define LOG0(lvl, str, ...) log_record(lvl, str, __VA_ARGS__);

#define fatal(...)  { LOG0(Fatal,   "fatal: ", __VA_ARGS__); abort(); }
#define error(...)  { LOG0(Error,   "error: ", __VA_ARGS__); }
#define warn(...)   { LOG0(Warning, "warn:  ", __VA_ARGS__); }
#if !defined(LOG_SILENT)
# define info(...)   { LOG0(Info,    "info:  ", __VA_ARGS__); }
# define debug(...)  { LOG0(Debug,   "debug: ", __VA_ARGS__); }
# define trace(...)  { LOG0(Trace,   "trace: ", __VA_ARGS__); }
#else /* LOG_SILENT */
# define info(...)
# define debug(...)
# define trace(...)
#endif /* LOG_SILENT */

#define NOT_IMPLEMENTED(x) { fatal("%s not implemented!\n", x); }

/**
 * Add an additional output destination for the log subsystem.
 *
 * @param writer    the writer to add.
 * @param descr     a descriptive string for debug purpose.
 * @return          true if successful, false otherwise.
 */
bool log_add_writer(log_writer_t writer, char const* descr);

/**
 * Formats and writes a string to the log. The message is multicast
 * to all registered log writers, of the associated level matches.
 *
 * @param lvl   the log level of the message.
 * @param fmt   the format string (printf like).
 * @param ...   the format parameters for the given format string.
 */
void log_write(log_level_t lvl, char const* fmt, ...);

/**
 * Format a timestamped record and emit it atomically across log destinations.
 * Formatting uses caller-private storage; destination access is interrupt-safe
 * and serialized independently of shared-kernel operations.
 *
 * @param lvl log level.
 * @param prefix severity label.
 * @param fmt message format.
 * @param ... message arguments.
 */
void log_record(log_level_t lvl, char const* prefix, char const* fmt, ...);

/**
 * Sets the acceptable log level for a specific log writer (destination),
 * or the accepted level for all writers (if dest == NULL).
 *
 * @param dest  the destination to change (NULL for all destinations).
 * @param lvl   the target log level to accept from now on.
 */
void log_set_level(char const* dest, log_level_t lvl);

