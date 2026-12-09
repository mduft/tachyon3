/* Host-side checks of the kernel heap's interrupt and lock discipline. */

#include "kheap.h"
#include "intr.h"
#include "spl.h"
#include "mem.h"
#include "log.h"

extern int printf(char const* format, ...);
extern void exit(int status);

static unsigned int interrupt_depth;
static spinlock_t* active_lock;
static bool guarded;
static char block;

bool intr_kernel_begin(void) {
    intr_disable();
    return false;
}

void intr_kernel_end(bool* acquired) {
    intr_enable(true);
}

void intr_disable(void) {
    ++interrupt_depth;
}

bool intr_enable(bool enable) {
    if(interrupt_depth)
        --interrupt_depth;
    return interrupt_depth == 0;
}

void spl_init(spinlock_t* lock) {
    lock->locked = 0;
}

void spl_lock(spinlock_t* lock) {
    intr_disable();
    if(lock->locked)
        exit(2);
    lock->locked = 1;
    active_lock = lock;
    intr_enable(true);
}

void spl_unlock(spinlock_t* lock) {
    lock->locked = 0;
    active_lock = NULL;
}

spc_t spc_current(void) { return 1; }
bool heap_init(heap_t* heap) { return true; }

static void check_guard(heap_t* heap) {
    guarded = heap == &kheap && interrupt_depth > 0 && active_lock && active_lock->locked;
}

void* heap_alloc(heap_t* heap, size_t bytes) {
    check_guard(heap);
    return &block;
}

void heap_free(heap_t* heap, void* mem) {
    check_guard(heap);
}

void* heap_realloc(heap_t* heap, void* mem, size_t bytes) {
    check_guard(heap);
    return &block;
}

void log_write(log_level_t level, char const* format, ...) {}
void log_record(log_level_t level, char const* prefix, char const* format, ...) {}
uint64_t systime(void) { return 0; }
void abort(void) { exit(2); for(;;); }

#define CHECK(condition) \
    do { \
        if(!(condition)) { \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            return 1; \
        } \
    } while(0)

int main(void) {
    kheap_init();
    CHECK(kheap_alloc(8) == &block && guarded);
    CHECK(interrupt_depth == 0 && !active_lock);
    guarded = false;
    kheap_free(&block);
    CHECK(guarded && interrupt_depth == 0 && !active_lock);
    guarded = false;
    intr_disable();
    CHECK(kheap_realloc(&block, 16) == &block && guarded);
    CHECK(interrupt_depth == 1 && !active_lock);
    intr_enable(true);
    printf("Host kernel heap guard tests passed\n");
    return 0;
}
