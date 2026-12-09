/* copyright (c) 2011 by markus duft <markus.duft@ssi-schaefer.com>
 * this file is part of the 'tachyon' operating system. */

#include "cpu.h"
#include "thread.h"
#include "log.h"
#include "mem.h"

static void* thr_ctx_extended(thr_context_t* context) {
    return (void*)ALIGN_UP((uintptr_t)context->extended, 16);
}

void thr_ctx_cpu_init(void) {
    uintptr_t cr0, cr4;
    asm volatile("mov %%cr0, %0; mov %%cr4, %1" : "=r"(cr0), "=r"(cr4));
    cr0 = (cr0 | (1u << 1)) & ~(uintptr_t)((1u << 2) | (1u << 3));
    cr4 = (cr4 | (1u << 9) | (1u << 10)) &
        ~(uintptr_t)((1u << 16) | (1u << 18));
    asm volatile("mov %0, %%cr0; mov %1, %%cr4; fninit"
                 :: "r"(cr0), "r"(cr4) : "memory");
    uint32_t mxcsr = 0x1f80;
    asm volatile("ldmxcsr %0" :: "m"(mxcsr));
}

void thr_ctx_init_extended(thr_context_t* ctx) {
    uint8_t* state = thr_ctx_extended(ctx);
    uint16_t control = 0x037f;
    uint32_t mxcsr = 0x1f80;
    memcpy(state, &control, sizeof(control));
    memcpy(state + 24, &mxcsr, sizeof(mxcsr));
}

void thr_ctx_save_extended(void) {
    void* state = thr_ctx_extended(thr_ctx_get());
    asm volatile("fxsave64 (%0)" :: "r"(state) : "memory");
}

void thr_ctx_restore_extended(void) {
    void* state = thr_ctx_extended(thr_ctx_get());
    asm volatile("fxrstor64 (%0)" :: "r"(state) : "memory");
}

thr_context_t* thr_ctx_get() {
    uintptr_t flags;
    asm volatile("pushfq; pop %0; cli" : "=r"(flags) :: "memory");
    uint32_t id = cpu_current_id();
    thr_context_t* context = cpu_locals(id)->context;
    if(flags & (1u << 9))
        asm volatile("sti" ::: "memory");
    return context;
}

void thr_ctx_set(thr_context_t* ctx) {
    cpu_locals(cpu_current_id())->context = ctx;
}

void spl_record_lock(void) {
    ++thr_ctx_get()->spinlocks;
}

void spl_record_unlock(void) {
    thr_context_t* context = thr_ctx_get();
    if(!context->spinlocks)
        fatal("spinlock released without ownership\n");
    --context->spinlocks;
}

