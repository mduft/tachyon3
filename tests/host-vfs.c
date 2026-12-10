#include "vfs.h"
#include "rd_image.h"
#include "rd.h"
#include "kheap.h"
#include "extp.h"
#include "mem.h"
#include "string.h"
#include "log.h"

extern void* malloc(__SIZE_TYPE__ size);
extern void* realloc(void* pointer, __SIZE_TYPE__ size);
extern void free(void* pointer);
extern int printf(char const*, ...);

heap_t kheap;
static size_t allocations;
static int fail_after = -1;

void* heap_alloc(heap_t* heap, size_t size) {
    if(fail_after == 0)
        return NULL;
    if(fail_after > 0)
        --fail_after;
    void* pointer = malloc(size);
    if(pointer)
        ++allocations;
    return pointer;
}
void heap_free(heap_t* heap, void* pointer) {
    if(pointer) {
        --allocations;
        free(pointer);
    }
}
void* heap_realloc(heap_t* heap, void* pointer, size_t size) {
    if(!pointer)
        return heap_alloc(heap, size);
    if(fail_after == 0)
        return NULL;
    if(fail_after > 0)
        --fail_after;
    return realloc(pointer, size);
}
void* kheap_alloc(size_t size) { return heap_alloc(&kheap, size); }
void* kheap_realloc(void* pointer, size_t size) { return heap_realloc(&kheap, pointer, size); }
void kheap_free(void* pointer) { heap_free(&kheap, pointer); }
void extp_iterate(char const* tag, extp_iterator_func_t callback) {}
void* mboot_find_rd(size_t* length) { return NULL; }
void log_record(log_level_t level, char const* prefix, char const* format, ...) {
    if(level < Info)
        abort();
}

#define CHECK(x) do { if(!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while(0)

static int test_paths(void) {
    path_t* path = path_create("//rd/./a/../b//", &kheap);
    CHECK(path && path->count == 2);
    char* text = path_string(path);
    CHECK(text && !strcmp(text, "/rd/b"));
    heap_free(&kheap, text);
    path_t* child = path_child(path, "c");
    CHECK(child && child->count == 3);
    path_destroy(child);
    CHECK(!path_child(path, "../c"));
    path_destroy(path);
    path = path_create("/../../", &kheap);
    CHECK(path && !path->count);
    text = path_string(path);
    CHECK(text && !strcmp(text, "/"));
    heap_free(&kheap, text);
    path_destroy(path);
    CHECK(!path_create("rd/a", &kheap));
    for(int i = 0; i < 5; ++i) {
        fail_after = i;
        path = path_create("/rd/a", &kheap);
        fail_after = -1;
        path_destroy(path);
        CHECK(!allocations);
    }
    return 0;
}

static ssize_t empty_list(fs_handle_t handle, size_t index, fs_dirent_t* entry) {
    return ERR_EOF;
}

static int test_vfs(void) {
    uint8_t bytes[256] = {0};
    rd_header_t* header = (rd_header_t*)bytes;
    *header = (rd_header_t){ RD_MAGIC, sizeof(*header), 2 };
    rd_file_t* first = (rd_file_t*)(bytes + sizeof(*header));
    *first = (rd_file_t){ sizeof(*first), sizeof(*header) + sizeof(*first), 4, "a" };
    memcpy(bytes + first->start, "abcd", 4);
    rd_file_t* second = (rd_file_t*)(bytes + first->start + first->size);
    *second = (rd_file_t){ sizeof(*second), first->start + first->size + sizeof(*second), 0, "empty" };
    CHECK(!rd_mount(bytes, first->start + 3));
    CHECK(!allocations);
    CHECK(rd_mount(bytes, sizeof(bytes)));
    CHECK(!rd_mount(bytes, sizeof(bytes)));
    path_t* root = path_create("/", &kheap);
    path_t* rd = path_create("/rd", &kheap);
    path_t* file_path = path_create("/rd/a", &kheap);
    path_t* missing = path_create("/rdd/a", &kheap);
    vfs_handle_t* directory = vfs_open(rd);
    CHECK(directory);
    fs_ops_t ops = *directory->obj->ops;
    CHECK(!vfs_mount(rd, ops));
    fs_dirent_t entry;
    CHECK(vfs_list_entry(directory, 0, &entry) == 0 && !strcmp(entry.name, "a"));
    CHECK(vfs_list_entry(directory, 1, &entry) == 0 && !strcmp(entry.name, "empty"));
    CHECK(vfs_list_entry(directory, 2, &entry) == ERR_EOF);
    CHECK(!vfs_unmount(rd));
    vfs_handle_t* file = vfs_open(file_path);
    CHECK(file);
    char data[8] = {0};
    CHECK(vfs_read(file, data, 2) == 2 && !memcmp(data, "ab", 2));
    CHECK(vfs_read(file, data, sizeof(data)) == 2 && !memcmp(data, "cd", 2));
    CHECK(vfs_read(file, data, sizeof(data)) == 0);
    CHECK(vfs_seek(file, -2, End) == 2);
    CHECK(vfs_seek(file, -3, Current) == ERR_INVALID);
    CHECK(vfs_read(file, data, 2) == 2 && !memcmp(data, "cd", 2));
    CHECK(vfs_seek(file, (off_t)(1ULL << 63), Current) == ERR_INVALID);
    CHECK(vfs_seek(file, 1, End) == ERR_INVALID);
    CHECK(vfs_write(file, data, 1) == ERR_READONLY);
    CHECK(vfs_list_entry(file, 0, &entry) == ERR_NOTDIR);
    CHECK(vfs_read(directory, data, 1) == ERR_ISDIR);
    CHECK(!vfs_open(missing));
    size_t baseline = allocations;
    for(int i = 0; i < 16; ++i) {
        fail_after = i;
        vfs_handle_t* attempted = NULL;
        ssize_t status = vfs_open_result(file_path, &attempted);
        fail_after = -1;
        CHECK(status == 0 || status == ERR_NOMEM);
        vfs_close(attempted);
        CHECK(allocations == baseline);
    }
    path_t* nested = path_create("/rd/sub", &kheap);
    CHECK(vfs_mount(nested, ops));
    path_t* nested_file = path_create("/rd/sub/a", &kheap);
    vfs_handle_t* inner = vfs_open(nested_file);
    CHECK(inner && vfs_read(inner, data, 4) == 4 && !memcmp(data, "abcd", 4));
    CHECK(!vfs_unmount(nested));
    vfs_close(inner);
    path_destroy(nested_file);
    CHECK(vfs_list_entry(directory, 2, &entry) == 0 && !strcmp(entry.name, "sub"));
    CHECK(vfs_list_entry(directory, 3, &entry) == ERR_EOF);
    path_t** listing = vfs_list(root);
    CHECK(listing && listing[0] && !listing[1]);
    char* text = path_string(listing[0]);
    CHECK(text && !strcmp(text, "/rd"));
    heap_free(&kheap, text);
    vfs_list_free(listing);
    path_t* empty = path_create("/empty", &kheap);
    fs_ops_t empty_ops = ops;
    empty_ops.list = empty_list;
    CHECK(vfs_mount(empty, empty_ops));
    listing = vfs_list(empty);
    CHECK(listing && !listing[0]);
    vfs_list_free(listing);
    CHECK(vfs_unmount(empty));
    path_destroy(empty);
    baseline = allocations;
    for(int i = 0; i < 25; ++i) {
        fail_after = i;
        listing = vfs_list(rd);
        fail_after = -1;
        vfs_list_free(listing);
        CHECK(allocations == baseline);
    }
    CHECK(vfs_unmount(nested));
    path_destroy(nested);
    vfs_close(file);
    vfs_close(directory);
    CHECK(vfs_unmount(rd));
    CHECK(vfs_unmount(rd));
    path_destroy(root);
    path_destroy(rd);
    path_destroy(file_path);
    path_destroy(missing);
    CHECK(!allocations);
    return 0;
}

int main(void) {
    if(test_paths() || test_vfs())
        return 1;
    printf("Host VFS tests passed\n");
    return 0;
}
