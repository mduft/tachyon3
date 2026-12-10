#include "bmap.h"
#include "kheap.h"
#include "list.h"
#include "path.h"
#include "log.h"
#include "mem.h"
#include "string.h"
#include "trim.h"
#include "time_math.h"
#include "tmr.h"
#include "intr.h"
#include "cpu.h"
#include "lapic.h"

extern void* malloc(__SIZE_TYPE__ size);
extern void free(void* ptr);
extern void* realloc(void* ptr, __SIZE_TYPE__ size);
extern int printf(char const* format, ...);

heap_t kheap;

void* heap_alloc(heap_t* heap, size_t size) {
    return malloc(size);
}

void heap_free(heap_t* heap, void* ptr) {
    free(ptr);
}

void* heap_realloc(heap_t* heap, void* ptr, size_t size) { return realloc(ptr, size); }

void* kheap_alloc(size_t size) { return heap_alloc(&kheap, size); }
void kheap_free(void* ptr) { heap_free(&kheap, ptr); }

static uint64_t test_uptime;
uint64_t systime() { return test_uptime; }

static tmr_cb_t timer_interrupt;
static uint32_t timer_count;
static unsigned int timers_fired;

static bool timer_init(tmr_cb_t callback) {
    timer_interrupt = callback;
    return true;
}

static bool timer_schedule(uint64_t us) {
    timer_count = time_timer_count(us, 1000000000);
    return true;
}

static tmr_gen_t* timer_extension(void) {
    static tmr_gen_t generator = { true, timer_init, timer_schedule };
    return &generator;
}

void extp_iterate(char const* tag, extp_iterator_func_t callback) {
    callback(tag, (extp_func_t)timer_extension, "host timer");
}
void intr_add(uint16_t num, intr_handler_t handler) {}
bool intr_kernel_begin(void) { return false; }
void intr_kernel_end(bool* acquired) {}
uint32_t cpu_current_id(void) { return 0; }
void lapic_eoi(void) {}
bool lapic_send_ipi(uint32_t id, uint32_t vector) { return false; }

void log_write(log_level_t level, char const* format, ...) {
    printf("Unexpected kernel log in host test: %s\n", format);
    abort();
}

void log_record(log_level_t level, char const* prefix, char const* format, ...) {
    if(level >= Info)
        return;
    log_write(level, format);
}

#define CHECK(condition) \
    do { \
        if(!(condition)) { \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            return 1; \
        } \
    } while(0)

static int test_list() {
    int a = 1, b = 2, c = 3;
    list_t* list = list_new();
    CHECK(list && list_size(list) == 0);
    list_add(list, &a);
    list_add(list, &c);
    list_insert(list, list_begin(list), &b);
    CHECK(list_size(list) == 3);
    CHECK(list_begin(list)->data == &a);
    CHECK(list_begin(list)->next->data == &b);
    CHECK(list->tail->data == &c);
    list_insert(list, NULL, &c);
    CHECK(list_size(list) == 4);
    CHECK(list_begin(list)->data == &c);
    CHECK(list_begin(list)->next->data == &a);
    CHECK(list->tail->data == &c);
    list_remove(list, &c);
    CHECK(list_size(list) == 3 && list_begin(list)->data == &a);
    list_remove(list, &a);
    list_remove(list, &c);
    CHECK(list_size(list) == 1 && list_begin(list)->data == &b);
    list_clear(list);
    CHECK(list_size(list) == 0 && list_begin(list) == NULL);
    CHECK(list_delete(list) == NULL);
    return 0;
}

static int test_bitmap() {
    uintptr_t storage[2];
    bitmap_t bitmap;
    size_t index = 0;
    memset(storage, 0xff, sizeof(storage));
    CHECK(bmap_init(&bitmap, storage, 100));
    CHECK(bitmap.set_cnt == 0 && !bmap_get(&bitmap, 99));
    bmap_set(&bitmap, 0, 1);
    bmap_set(&bitmap, 1, 1);
    bmap_set(&bitmap, 1, 1);
    CHECK(bmap_get(&bitmap, 0) && bmap_get(&bitmap, 1) && bitmap.set_cnt == 2);
    CHECK(bmap_search(&bitmap, &index, 0, 2, 1, BMAP_SRCH_FORWARD));
    CHECK(index == 2);
    bmap_set(&bitmap, 0, 0);
    bmap_set(&bitmap, 0, 0);
    CHECK(!bmap_get(&bitmap, 0) && bitmap.set_cnt == 1);

    /* bits beyond the first 32 must land where they are read from */
    bmap_set(&bitmap, 40, 1);
    CHECK(bmap_get(&bitmap, 40) && !bmap_get(&bitmap, 8) && (storage[0] >> 40 & 1));

    /* bounds: the bit count itself is out of range. */
    bmap_set(&bitmap, 100, 1);
    CHECK(bmap_get(&bitmap, 100) == 0 && bitmap.set_cnt == 2);

    /* fill is [start, end), may end exactly at the bit count */
    CHECK(bmap_fill(&bitmap, 1, 90, 100));
    CHECK(bmap_get(&bitmap, 90) && bmap_get(&bitmap, 99));
    CHECK(!bmap_fill(&bitmap, 1, 90, 101) && !bmap_fill(&bitmap, 1, 5, 4));
    CHECK(bmap_fill(&bitmap, 0, 90, 99) && !bmap_get(&bitmap, 98) && bmap_get(&bitmap, 99));

    bmap_clear(&bitmap, 1);
    CHECK(bmap_get(&bitmap, 99) && bitmap.set_cnt == 100 && bmap_fdeg(&bitmap) == 100);
    bmap_clear(&bitmap, 0);
    CHECK(!bmap_get(&bitmap, 99) && bitmap.set_cnt == 0);

    bitmap_t* alloc = bmap_new(70);
    CHECK(alloc && alloc->allocated && !bmap_get(alloc, 69));
    bmap_set(alloc, 69, 1);
    CHECK(bmap_get(alloc, 69));
    bmap_delete(alloc);
    return 0;
}

static int test_strrstr() {
    char const* s = "abcabcab";
    CHECK(strrstr(s, "abc") == s + 3);
    CHECK(strrstr(s, "ab") == s + 6);
    CHECK(strrstr(s, "a") == s + 6);
    CHECK(strrstr(s, "abcabcab") == s);
    CHECK(strrstr(s, "x") == NULL);
    CHECK(strrstr("ab", "abc") == NULL);
    CHECK(strrstr("", "a") == NULL);
    return 0;
}

static int test_path() {
    path_t* path = path_create("/this/is/a/path", &kheap);
    CHECK(path && path->count == 4);
    char* str = path_string(path);
    CHECK(str && strcmp(str, "/this/is/a/path") == 0);
    return 0;
}

static int test_text_and_memory() {
    char text[] = " \t tachyon \r\n";
    char overlap[] = "abcdef";
    CHECK(strcmp(trim(text), "tachyon") == 0);
    CHECK(strcmp(trim(text), "tachyon") == 0);
    memmove(overlap + 1, overlap, 5);
    CHECK(strcmp(overlap, "aabcde") == 0);
    CHECK(strncmp("tachyon", "tach", 4) == 0);
    CHECK(strstr("tachyon", "chy") != NULL);
    return 0;
}

static int test_time_math() {
    /* Jittery/missed interrupt boundaries must not add nominal tick periods
     * or discard the fractional cycle remainder at each boundary. */
    uint64_t hz = 2500000123ull;
    uint64_t epoch = 7000000;
    CHECK(time_cycles_us(hz * 120 / 1000, hz) == 119999);
    CHECK(time_cycles_us(hz / 4, hz) == 249999);
    CHECK(time_cycles_us(hz * 3, hz) == 3000000);
    CHECK(epoch + time_cycles_us(hz * 120 / 1000, hz) <
          epoch + time_cycles_us(hz / 4, hz));
    CHECK(time_cycles_us(1000000000000000000ull, hz) == 399999980320000);

    CHECK(time_timer_count(0, hz) == 1);
    CHECK(time_timer_count(1, 1500000) == 2);
    CHECK(time_timer_count(5000, 24500123) == 122501);
    CHECK(time_timer_count(4294967, 1000000000) == 4294967000u);
    CHECK(time_timer_count(4294968, 1000000000) == 0xffffffffu);
    CHECK(time_timer_count((uint64_t)-1, hz) == 0xffffffffu);
    CHECK(time_timer_count(1, TIME_MAX_HZ) == 1000000);

    uint64_t remaining = 10000000;
    size_t interrupts = 0;
    while(remaining) {
        uint32_t count = time_timer_count(remaining, 1000000000);
        uint64_t elapsed = time_cycles_us(count, 1000000000);
        CHECK(elapsed > 0);
        remaining = elapsed >= remaining ? 0 : remaining - elapsed;
        CHECK(++interrupts <= 3);
    }
    CHECK(interrupts == 3);

    uint64_t jitter[] = { 100000000, 99000000, 101000000, 500000000, 0 };
    CHECK(time_calibration_hz(jitter) == 100000000);
    uint64_t unstable[] = { 100000000, 110000000, 120000000, 130000000, 140000000 };
    CHECK(time_calibration_hz(unstable) == 0);
    uint64_t stopped[] = { 0, 0, 0, 0, 0 };
    CHECK(time_calibration_hz(stopped) == 0);
    return 0;
}

static void timer_callback(void) { ++timers_fired; }

static int test_long_timer() {
    tmr_init();
    CHECK(tmr_schedule(timer_callback, 10000000, true));
    CHECK(timer_count == 0xffffffffu && timers_fired == 0);
    test_uptime = 4294967;
    timer_interrupt();
    CHECK(timer_count == 0xffffffffu && timers_fired == 0);
    test_uptime = 8589934;
    timer_interrupt();
    CHECK(timer_count == 1410066000u && timers_fired == 0);
    test_uptime = 10000000;
    timer_interrupt();
    CHECK(timers_fired == 1);
    timer_interrupt();
    CHECK(timers_fired == 1);
    return 0;
}

int main(void) {
    if(test_list() || test_bitmap() || test_strrstr() || test_path() ||
       test_text_and_memory() || test_time_math() || test_long_timer())
        return 1;
    printf("Host tests passed\n");
    return 0;
}
