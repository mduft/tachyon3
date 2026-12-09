/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once

/**
 * Create the kernel lifecycle worker and register it with the scheduler.
 *
 * The worker reaps terminated threads after their contexts have been switched
 * away from, destroys empty user processes, and halts when shutdown begins.
 * The scheduler and core process must already be initialized.
 */
void lifecycle_init(void);
