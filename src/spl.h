/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "tachyon.h"

/**
 * Defines a spinlock. may contain more information
 * in the future.
 */
typedef struct {
    uintptr_t locked;    /**< whether the spinlock is locked (and by which cpu). KEEP THIS FIRST */
} spinlock_t;

/**
 * Initializes a spinlock to default values.
 */
void spl_init(spinlock_t* lock);

/**
 * Locks the spinlock. Blocks until the lock is held and disables interrupts
 * until the matching unlock, preventing preemption while it is held. The
 * holder must not explicitly schedule until it has released the lock.
 * Waiters poll TLB invalidations without enabling interrupts. Acquire any
 * required shared-kernel scope before subsystem locks, never while holding one.
 *
 * @param lock  the spinlock to lock.
 */
void spl_lock(spinlock_t* lock);

/**
 * Tries to lock the spinlock once. On success, interrupts remain disabled
 * until the matching unlock; on failure the previous nesting is restored.
 *
 * @param lock  the spinlock to lock.
 */
bool spl_try_lock(spinlock_t* lock);

/**
 * Releases the lock and restores the interrupt-disable nesting from acquisition.
 *
 * @param lock  the spinlock to unlock.
 */
void spl_unlock(spinlock_t* lock);

/**
 * Lock with interrupts already disabled, without changing interrupt nesting.
 * Only for scheduler context handoff, where acquisition and release can occur
 * under different thread contexts.
 *
 * @param lock lock to acquire.
 */
void spl_lock_noirq(spinlock_t* lock);

/**
 * Release a lock acquired with spl_lock_noirq(), with interrupts disabled.
 *
 * @param lock lock to release.
 */
void spl_unlock_noirq(spinlock_t* lock);

/**
 * Determines whether a given lock is currently locked.
 */
bool spl_locked(spinlock_t* lock);

/**
 * Determines whether a given lock is held by the current cpu.
 */
bool spl_mine(spinlock_t* lock);

