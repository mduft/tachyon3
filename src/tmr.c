/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "tachyon.h"
#include "extp.h"
#include "log.h"
#include "tmr.h"
#include "list.h"
#include "kheap.h"
#include "systime.h"
#include "intr.h"
#include "lapic.h"
#include "cpu.h"

// TODO: per CPU?
static tmr_gen_t* _generator = NULL;
static list_t* _timers = NULL;
static uint32_t timer_cpu;

typedef struct {
    uint64_t expire;    /**< timer expiration target time */
    uint64_t period;    /**< timer period, or zero if oneshot */
    tmr_cb_t callback;  /**< callback to call on timer expiration */
} tmr_t;

static void tmr_handle_tick();

static bool tmr_update_handler(interrupt_t* state) {
    lapic_eoi();
    tmr_handle_tick();
    return true;
}

static void tmr_init_handler(char const* tag, extp_func_t cb, char const* descr) {
    // TODO: choose best, for now, take first.
    if(_generator)
        return;

    tmr_gen_t* p = ((tmr_extp_t)cb)();

    if(!p || (p && !p->supported)) {
        trace("timer generator %s not available!\n", descr);
        return;
    }

        if(!p->init(tmr_handle_tick)) {
            warn("failed to initialize timer generator %s\n", descr);
            return;
        }

        info("chosen \"%s\" timer generator\n", descr);
        _generator = p;
    }

void tmr_init() {
    timer_cpu = cpu_current_id();
    intr_add(IRQ_TIMER_UPDATE, tmr_update_handler);
    // find all timesource extensions, and choose one of them!
    // maybe make this configurable somehow? kernel command line?
    // config file?
    extp_iterate(EXTP_TIMERGEN, tmr_init_handler);

    if(!_generator)
        fatal("no timer generator found!\n");

    _timers = list_new();
}

static void tmr_resched_sorted(tmr_t* tmr) {
    list_node_t* preceding = NULL;
    list_node_t* node = list_begin(_timers);

    while(node) {
        tmr_t const* other = node->data;

        if(other->expire >= tmr->expire)
            break;

        preceding = node;
        node = node->next;
    }

    list_insert(_timers, preceding, tmr);
}

static void tmr_handle_expired(tmr_t* tmr) {
    tmr->callback();

    list_remove(_timers, tmr);

    if(tmr->period) {
        uint64_t current = systime();
        tmr->expire = current + tmr->period;
        tmr_resched_sorted(tmr);
    } else {
        kheap_free(tmr);
    }
}

static void tmr_do_handle_tick() {
    list_node_t* node = list_begin(_timers);
    uint64_t current = systime();

    while(node) {
        tmr_t* tmr = (tmr_t*)node->data;
        node = node->next;

        if(tmr->expire <= current) {
            tmr_handle_expired(tmr);
        } else {
            break;
        }
    }
}

static void tmr_set_next_tick() {
    uint64_t current = systime();

    list_node_t* node = list_begin(_timers);

    if(node) {
        tmr_t* tmr = (tmr_t*)node->data;

        uint64_t timeout = tmr->expire > current ? tmr->expire - current : 0;
        if(timeout < TMR_MIN_TIMEOUT)
            timeout = TMR_MIN_TIMEOUT;

        trace("scheduling timer for %lu (delta %lu)\n", tmr->expire, timeout);
        if(!_generator->schedule(timeout))
            fatal("cannot program the next timer interrupt\n");
    } else {
        if(!_generator->schedule(TMR_MAX_TIMEOUT))
            fatal("cannot program the idle timer interrupt\n");
    }
}

bool tmr_schedule(tmr_cb_t callback, uint64_t us, bool oneshot) {
    INTR_KERNEL_GUARD;
    if(!callback) {
        warn("timer without callback!\n");
        return false;
    }

    uint64_t current = systime();
    if(us > (uint64_t)-1 - current) {
        warn("timer deadline is out of range\n");
        return false;
    }

    tmr_t* pt = kheap_alloc(sizeof(tmr_t));

    if(!pt) {
        warn("out of memory scheduling timer!\n");
        return false;
    }

    pt->expire = us + current;
    pt->callback = callback;
    pt->period = (oneshot ? 0 : us);

    tmr_resched_sorted(pt);
    if(cpu_current_id() == timer_cpu)
        tmr_set_next_tick();
    else if(!lapic_send_ipi(timer_cpu, IRQ_TIMER_UPDATE))
        fatal("cannot update timer owner CPU\n");

    return true;
}

static void tmr_handle_tick() {
    tmr_do_handle_tick();
    tmr_set_next_tick();
}

