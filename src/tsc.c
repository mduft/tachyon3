/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "tsc.h"
#include "rtc.h"
#include "cpu.h"
#include "time_math.h"

#include <extp.h>
#include <log.h>
#include <intr.h>
#ifdef TACHYON_TEST_BOOT
#include "cmd.h"
#include "string.h"
#endif

#define CALIBRATE_INTERVALS 16
#define CALIBRATE_WAIT_LOOPS 100000000u

static uint64_t _tsc_hz;
static bool _rdtscp;
static bool calibration_done;
static uint64_t calibration_start;
static size_t calibration_turns;
static size_t calibration_count;
static uint64_t calibration_samples[TIME_CALIBRATION_SAMPLES];

static void tsc_serialize(void) {
    uint32_t a = 0, b, c, d;
    asm volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d) : : "memory");
}

uint64_t tsc_read() {
    uint32_t lo, hi;

    tsc_serialize();
    asm volatile("rdtsc" : "=a"(lo), "=d"(hi) : : "memory");
    tsc_serialize();

    return ((uint64_t)hi << 32) | lo;
}

void tsc_read_p(uint64_t* timer, uint32_t* cpuid) {
    uint32_t lo, hi;

    if(!_rdtscp)
        fatal("RDTSCP is not available\n");
    tsc_serialize();
    asm volatile("rdtscp" : "=a"(lo), "=d"(hi), "=c"(*cpuid) : : "memory");
    tsc_serialize();

    *timer = ((uint64_t)hi << 32) | lo;
}

uint64_t tsc_hz() {
    return _tsc_hz;
}

static bool tsc_calibrate(uint64_t time, uint64_t incr) {
    uint64_t current = tsc_read();
    if(!calibration_turns) {
        calibration_start = current;
        calibration_turns = 1;
        return true;
    }
    if(++calibration_turns <= CALIBRATE_INTERVALS)
        return true;

    /* Sixteen periods at 128 Hz are exactly 1/8 second. */
    uint64_t cycles = current - calibration_start;
    calibration_samples[calibration_count++] =
        current > calibration_start && cycles <= TIME_MAX_HZ / 8 ? cycles * 8 : 0;
    calibration_start = current;
    calibration_turns = 1;
    if(calibration_count < TIME_CALIBRATION_SAMPLES)
        return true;
    _tsc_hz = time_calibration_hz(calibration_samples);
    __atomic_store_n(&calibration_done, true, __ATOMIC_RELEASE);
    return false;
}

void tsc_init() {
    if(intr_state())
        fatal("interrupts may not be enabled in tsc_init()!\n");

    if(!(cpuid(CPUID_01H).dx & (1u << 4)))
        fatal("system time requires a timestamp counter\n");
    uint32_t max_ext = cpuid(CPUID_8_0H).ax;
    _rdtscp = max_ext >= 0x80000001u && (cpuid(0x80000001u).dx & (1u << 27));
    if(max_ext < 0x80000007u || !(cpuid(0x80000007u).dx & (1u << 8)))
        warn("TSC has no invariant-rate guarantee; clock accuracy is not assured\n");

    calibration_turns = calibration_count = 0;
    __atomic_store_n(&calibration_done, false, __ATOMIC_RELAXED);
    size_t wait_loops = CALIBRATE_WAIT_LOOPS;
#ifdef TACHYON_TEST_BOOT
    for(char const** argument = cmd_get(); *argument; ++argument)
        if(strcmp(*argument, "-tsc-test-timeout") == 0)
            wait_loops = 10000;
#endif
    uint8_t old_rate = rtc_set_rate(RTC_RATE_128HZ);
    if(wait_loops == CALIBRATE_WAIT_LOOPS)
        rtc_calibrate(tsc_calibrate);

    intr_enable(true);

    size_t loops = 0;
    while(!__atomic_load_n(&calibration_done, __ATOMIC_ACQUIRE) &&
          loops++ < wait_loops)
        asm volatile("pause");

    intr_disable();
    rtc_calibrate(NULL);
    rtc_set_rate(old_rate);
    if(!calibration_done || !_tsc_hz)
        fatal("TSC calibration timed out or produced inconsistent samples\n");

    info("tsc calibrated to %ld hz\n", _tsc_hz);
}

