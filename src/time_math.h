/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#pragma once

#include "tachyon.h"

#define TIME_MAX_HZ 1000000000000ull
#define TIME_CALIBRATION_SAMPLES 5

/**
 * Convert elapsed cycles to whole microseconds without overflowing the
 * intermediate product. Requires 0 < hz <= TIME_MAX_HZ and a representable
 * result. Keep a fixed cycle epoch to avoid rounding once per interrupt.
 */
static inline uint64_t time_cycles_us(uint64_t cycles, uint64_t hz) {
    return (cycles / hz) * 1000000 + (cycles % hz) * 1000000 / hz;
}

/**
 * Convert a relative microsecond delay to a nonzero 32-bit timer count,
 * rounding up and saturating at the device limit. Requires
 * 0 < hz <= TIME_MAX_HZ. Saturated one-shots must recheck their absolute
 * software deadline and rearm; saturation does not mean expiration.
 */
static inline uint32_t time_timer_count(uint64_t us, uint64_t hz) {
    uint64_t limit = 0xffffffffull * 1000000;
    if(us > limit / hz)
        return 0xffffffffu;
    uint64_t product = us * hz;
    uint64_t count = product / 1000000 + (product % 1000000 != 0);
    return count ? count : 1;
}

/**
 * Select a median frequency from five measurements, tolerating two outliers.
 * Sorts the caller-owned samples in place. Returns zero if fewer than three
 * samples are within 2% of the median or the median is outside (0, TIME_MAX_HZ].
 * A successful estimate is not proof of an invariant or synchronized clock.
 */
static inline uint64_t time_calibration_hz(uint64_t samples[TIME_CALIBRATION_SAMPLES]) {
    for(size_t i = 1; i < TIME_CALIBRATION_SAMPLES; ++i) {
        uint64_t value = samples[i];
        size_t j = i;
        while(j && samples[j - 1] > value) {
            samples[j] = samples[j - 1];
            --j;
        }
        samples[j] = value;
    }
    uint64_t median = samples[TIME_CALIBRATION_SAMPLES / 2];
    if(!median || median > TIME_MAX_HZ)
        return 0;
    size_t inliers = 0;
    for(size_t i = 0; i < TIME_CALIBRATION_SAMPLES; ++i) {
        uint64_t difference = samples[i] > median ? samples[i] - median : median - samples[i];
        if(difference <= median / 50)
            ++inliers;
    }
    return inliers >= 3 ? median : 0;
}
