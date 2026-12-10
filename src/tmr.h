/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "tachyon.h"
#include "extp.h"

/** defines the maximum timeout microseconds if no timer is present */
#define TMR_MAX_TIMEOUT    (10 * 1000)

/** defines the minimum sleep time for the timer */
#define TMR_MIN_TIMEOUT    (50)

/** Signature of a callback to be called on every timer iteration */
typedef void (*tmr_cb_t)();

/** Describes a hardware interrupt generator, independent of system uptime. */
typedef struct {
    bool supported;                         /**< indicated whether timesource is supported. */
    bool (*init)(tmr_cb_t callback);        /**< intialize the timesource for the given callback */
    bool (*schedule)(uint64_t us);          /**< Arm a relative delay, rounding up. May clamp to the hardware maximum; the dispatcher rechecks absolute deadlines and rearms. False means programming failed. */
} tmr_gen_t;

/** Signature of the timesource extension point function */
typedef tmr_gen_t* (*tmr_extp_t)();

/**
 * Initializes the timer subsystem by dynamically determining available
 * timer devices.
 */
void tmr_init();

/**
 * Schedule a timer callback to be called once or periodically.
 * Safe from any CPU after tmr_init(). Queue insertion is serialized; AP
 * registration notifies the BSP without changing the AP's scheduling timer.
 * Callbacks run on the BSP in interrupt context, with interrupts disabled and
 * kernel handoff ownership. They must not block; registration never invokes
 * callbacks inline. Callback and referenced state must outlive expiration.
 *
 * @param callback  the function which will be called when the timeout expires.
 * @param us        timeout in microseconds.
 * @param oneshot   whether oneshot is requested, or periodic.
 * @return          true if queued, false for a missing callback, unrepresentable
 *                  absolute deadline or allocation failure.
 */
bool tmr_schedule(tmr_cb_t callback, uint64_t us, bool oneshot);

