/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "lapic.h"
#include "tsc.h"
#include "msr.h"
#include "cpu.h"
#include "time_math.h"

#include <tmr.h>
#include <extp.h>
#include <intr.h>
#include <log.h>
#include <systime.h>
#include <sched.h>

#define CALIBRATE_COUNT     0xFFFFFFFF
#define CALIBRATE_US        20000
#define CALIBRATE_WAIT_LOOPS 10000000u

// TODO: per CPU?
static tmr_cb_t _master;
static uint64_t _lapic_hz;

static bool lapic_tmr_handler(interrupt_t* state) {
    if(!lapic_is_bsp())
        sched_schedule();
    else if(_master)
        _master();

    lapic_eoi();
    return true;
}

bool lapic_timer_start_ap(void) {
    if(intr_state() || !_lapic_hz ||
       SCHED_TIMESLICE_US > 0xffffffffull * 1000000 / _lapic_hz)
        return false;
    uint32_t count = time_timer_count(SCHED_TIMESLICE_US, _lapic_hz);
    APIC_REG(APIC_REG_DIVIDE_CONFIG) = 0xb;
    APIC_REG(APIC_REG_LVT_TIMER) = IRQ_LAPIC_TIMER | APIC_TM_PERIODIC;
    APIC_REG(APIC_REG_INITIAL_COUNT) = count;
    return true;
}

static bool lapic_tmr_calibrate(void) {
    uint64_t hz = tsc_hz();
    if(!hz)
        return false;
    uint64_t target = hz * CALIBRATE_US / 1000000;
    uint64_t samples[TIME_CALIBRATION_SAMPLES];
    for(size_t i = 0; i < TIME_CALIBRATION_SAMPLES; ++i) {
        APIC_REG(APIC_REG_INITIAL_COUNT) = CALIBRATE_COUNT;
        uint64_t start = tsc_read();
        uint32_t first = APIC_REG(APIC_REG_CURRENT_COUNT);
        uint64_t current;
        size_t loops = 0;
        do {
            asm volatile("pause");
            current = tsc_read();
            if(current < start || ++loops == CALIBRATE_WAIT_LOOPS)
                return false;
        } while(current - start < target);
        uint32_t last = APIC_REG(APIC_REG_CURRENT_COUNT);
        uint64_t elapsed = time_cycles_us(current - start, hz);
        if(!last || last >= first || !elapsed)
            return false;
        samples[i] = (uint64_t)(first - last) * 1000000 / elapsed;
    }
    _lapic_hz = time_calibration_hz(samples);
    return _lapic_hz != 0;
}

static bool lapic_tmr_init(tmr_cb_t master) {
    if(intr_state())
        fatal("interrupts may not be enabled in lapic_tmr_init()!\n");

    _master = master;

    APIC_REG(APIC_REG_LVT_TIMER) = IRQ_LAPIC_TIMER | APIC_TIMER_MASKED;
    APIC_REG(APIC_REG_DIVIDE_CONFIG) = 0xB;
    bool calibrated = lapic_tmr_calibrate();
    APIC_REG(APIC_REG_INITIAL_COUNT) = 0;
    if(!calibrated) {
        warn("local APIC timer calibration timed out or produced inconsistent samples\n");
        return false;
    }

    info("local apic timer calibrated to %ld hz\n", _lapic_hz);

    intr_add(IRQ_LAPIC_TIMER, lapic_tmr_handler);
    APIC_REG(APIC_REG_LVT_TIMER) = IRQ_LAPIC_TIMER;

    return true;
}

static bool lapic_tmr_sched(uint64_t us) {
    if(!_lapic_hz) {
        warn("cannot schedule an uncalibrated local APIC timer\n");
        return false;
    }
    uint32_t cnt = time_timer_count(us, _lapic_hz);

    APIC_REG(APIC_REG_LVT_TIMER) = IRQ_LAPIC_TIMER;
    APIC_REG(APIC_REG_INITIAL_COUNT) = cnt;

    return true;
}

static tmr_gen_t* lapic_tmr_extp() {
    static tmr_gen_t _lapic_tmr = {
        .init = lapic_tmr_init,
        .schedule = lapic_tmr_sched,
    };

    /* TODO: better solution ... ? */
    _lapic_tmr.supported = lapic_is_enabled();

    return &_lapic_tmr;
}

uint32_t lapic_tmr_current() {
    return APIC_REG(APIC_REG_CURRENT_COUNT);
}

INSTALL_EXTENSION(EXTP_TIMERGEN, lapic_tmr_extp, "local apic timer");
