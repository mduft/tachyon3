/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "rtc.h"
#include "tsc.h"
#include "ioapic.h"
#include "lapic.h"

#include <extp.h>
#include <intr.h>
#include <io.h>
#include <log.h>
#include <intr.h>
#include <systime.h>

#define RTC_ADDR    0x70
#define RTC_DATA    0x71

#define RTC_REG_SECONDS     0x0
#define RTC_REG_ALARM_SEC   0x1
#define RTC_REG_MINUTES     0x2
#define RTC_REG_ALARM_MIN   0x3
#define RTC_REG_HOURS       0x4
#define RTC_REG_ALARM_HRS   0x5
#define RTC_REG_WEEKDAY     0x6
#define RTC_REG_DAYOFMON    0x7
#define RTC_REG_MONTH       0x8
#define RTC_REG_YEAR        0x9

#define RTC_REG_STATE_A     0xA
#define RTC_REG_STATE_B     0xB
#define RTC_REG_STATE_C     0xC

#define RTC_A_DIVIDER_32768 (2 << 4)    /**< default divider, only stable time source */
#define RTC_A_UPD_PROGRESS  (1 << 7)    /**< time update in progress */

#define RTC_B_AUTO_DST      (1)         /**< enables automatic DST switching in April & October */
#define RTC_B_24_HRS        (1 << 1)    /**< 24 hours mode, else 12 hours */
#define RTC_B_BINARY        (1 << 2)    /**< Binary clock, BCD otherwise. */
#define RTC_B_SQ_WAVE       (1 << 3)    /**< Square wave output mode */
#define RTC_B_INT_UPD_END   (1 << 4)    /**< send interrupt when clock updated */
#define RTC_B_INT_ALARM     (1 << 5)    /**< interrupt when alarm time expired */
#define RTC_B_INT_PERIODIC  (1 << 6)    /**< enable periodic interrupt at programmed rate */
#define RTC_B_CLOCK_FREEZE  (1 << 7)    /**< freeze clock to enable setting it */

#define RTC_INCREMENT_US(x) \
    ((1*1000*1000) / (32768 >> ((x)-1)))

static uint64_t _systime = 0;
static bool _rtc_bin;
static bool _rtc_24;
static uint32_t _increment;
static uint64_t _tsc_at_tick = 0;
static uint64_t _tsc_hz = 0;
static unsigned int clock_sequence;

static rtc_calibrate_cb_t _calibrate = NULL;

static uint64_t rtc_interpolate(uint64_t current, uint64_t base, uint64_t tick, uint64_t hz) {
    uint64_t tsc_us = 0;
    if(hz && current > tick) {
        uint64_t ticks = current - tick;
        tsc_us = (ticks / hz) * 1000000 +
                 ((ticks % hz) * 1000000) / hz;
    }
    return base + tsc_us;
}

static bool rtc_tick_handler(interrupt_t* state) {
    intr_disable();
    uint64_t current = tsc_read();
    uint64_t next = _systime + _increment;
    uint64_t elapsed = rtc_interpolate(current, _systime, _tsc_at_tick, _tsc_hz);
    __atomic_add_fetch(&clock_sequence, 1, __ATOMIC_SEQ_CST);
    __atomic_store_n(&_systime, elapsed > next ? elapsed : next, __ATOMIC_RELAXED);
    __atomic_store_n(&_tsc_at_tick, current, __ATOMIC_RELAXED);
    __atomic_add_fetch(&clock_sequence, 1, __ATOMIC_RELEASE);

    if(_calibrate) {
        if(!_calibrate(_systime, _increment))
            _calibrate = NULL;
    }

    // need to read/discard register C, which gives information about the type
    // of interrupt (which only can be periodic for now), to get another
    // one from the chip. otherwise, IRQ8 will be inhibited.
    outb(RTC_REG_STATE_C, RTC_ADDR);
    (void)inb(RTC_DATA);

    lapic_eoi();
    intr_enable(true);

    return true;
}

static void rtc_init() {
    intr_add(IRQ_NUM(8), rtc_tick_handler);

    rtc_set_rate(RTC_RATE_8HZ);

    outb(RTC_REG_STATE_B, RTC_ADDR);
    uint8_t b = inb(RTC_DATA);
    outb(RTC_REG_STATE_B, RTC_ADDR);
    outb(b | RTC_B_INT_PERIODIC, RTC_DATA);

    _rtc_bin = (b & RTC_B_BINARY);
    _rtc_24  = (b & RTC_B_24_HRS);

    info("realtime clock at %d us per tick, bin: %d, 24h: %d\n", _increment, _rtc_bin, _rtc_24);

    ioapic_enable(8, lapic_cpuid());

    tsc_init();
    __atomic_store_n(&_tsc_hz, tsc_hz(), __ATOMIC_RELEASE);
}

static systime_desc_t const* rtc_ext() {
    static systime_desc_t _desc = {
        .systime_init_func = rtc_init,
        .systime_us_func = rtc_systime,
        .accuracy = Good
    };

    return &_desc;
}

INSTALL_EXTENSION(EXTP_SYSTIME, rtc_ext, "realtime clock");

uint64_t rtc_systime() {
    for(;;) {
        unsigned int sequence = __atomic_load_n(&clock_sequence, __ATOMIC_ACQUIRE);
        if(sequence & 1) {
            asm volatile("pause");
            continue;
        }
        uint64_t base = __atomic_load_n(&_systime, __ATOMIC_RELAXED);
        uint64_t tick = __atomic_load_n(&_tsc_at_tick, __ATOMIC_RELAXED);
        uint64_t hz = __atomic_load_n(&_tsc_hz, __ATOMIC_ACQUIRE);
        uint64_t current = tsc_read();
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if(sequence == __atomic_load_n(&clock_sequence, __ATOMIC_RELAXED))
            return rtc_interpolate(current, base, tick, hz);
    }
}

uint8_t rtc_set_rate(uint8_t rate) {
    if(rate < RTC_RATE_8192HZ || rate > RTC_RATE_2HZ)
        fatal("RTC rate out of range: 0x%x!\n", rate);

    outb(RTC_REG_STATE_A, RTC_ADDR);
    uint8_t old = inb(RTC_DATA);
    outb(RTC_REG_STATE_A, RTC_ADDR);
    outb(RTC_A_DIVIDER_32768 | rate, RTC_DATA);

    _increment = RTC_INCREMENT_US(rate);

    return old & 0xF;
}

void rtc_calibrate(rtc_calibrate_cb_t callback) {
    _calibrate = callback;
}
