#include "bmap.h"
#include "kheap.h"
#include "list.h"
#include "path.h"
#include "log.h"
#include "mem.h"
#include "string.h"
#include "trim.h"

extern void* malloc(__SIZE_TYPE__ size);
extern void free(void* ptr);
extern int printf(char const* format, ...);

heap_t kheap;

void* heap_alloc(heap_t* heap, size_t size) {
    return malloc(size);
}

void heap_free(heap_t* heap, void* ptr) {
    free(ptr);
}

void* kheap_alloc(size_t size) { return heap_alloc(&kheap, size); }
void kheap_free(void* ptr) { heap_free(&kheap, ptr); }

uint64_t systime() {
    return 0;
}

void log_write(log_level_t level, char const* format, ...) {
    printf("Unexpected kernel log in host test: %s\n", format);
    abort();
}

void log_record(log_level_t level, char const* prefix, char const* format, ...) {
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

int main(void) {
    if(test_list() || test_bitmap() || test_strrstr() || test_path() || test_text_and_memory())
        return 1;
    printf("Host tests passed\n");
    return 0;
}
