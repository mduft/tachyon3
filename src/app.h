/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once
#include "thread.h"

thread_t* app_start(char const* bundle_name);
thread_t* app_start_init(char const* bundle_name);
