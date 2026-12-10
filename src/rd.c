/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */
#include "tachyon.h"
#include "rd.h"
#include "vfs.h"
#include "extp.h"
#include "mboot.h"
#include "log.h"
#include "kheap.h"
#include "rd_image.h"
#include "mem.h"
#include "string.h"

static void const* rd;
static size_t rd_length;
static fs_desc_t rd_desc = { "initial RAM disk", "rd" };

typedef struct {
    fs_objtype_t type;
    uint8_t const* data;
    size_t size;
    size_t position;
} rd_handle_t;

bool rd_find(char const* name, void const** file, size_t* size) {
    return rd_image_find(rd, rd_length, name, file, size);
}

static bool rd_get(path_t* path, fs_obj_t* object) {
    if(!path || !object)
        return false;
    if(!path->count) {
        *object = (fs_obj_t){ .type = Directory, .path = path };
        return true;
    }
    void const* data;
    size_t size;
    if(path->count != 1 || !rd_find(path->components[0], &data, &size))
        return false;
    *object = (fs_obj_t){ .type = File, .path = path };
    return true;
}

static fs_handle_t rd_open(path_t* path, fs_mode_t mode) {
    fs_obj_t object;
    if(mode != ReadOnly || !rd_get(path, &object))
        return NO_HANDLE;
    void const* data = NULL;
    size_t size = 0;
    if(object.type == File && !rd_find(path->components[0], &data, &size))
        return NO_HANDLE;
    rd_handle_t* handle = kheap_alloc(sizeof(*handle));
    if(!handle)
        return NO_HANDLE;
    *handle = (rd_handle_t){ .type = object.type, .data = data, .size = size };
    return (fs_handle_t)handle;
}

static void rd_close(fs_handle_t handle) {
    kheap_free((void*)handle);
}

static ssize_t rd_read(fs_handle_t raw, void* buffer, size_t length) {
    rd_handle_t* handle = (rd_handle_t*)raw;
    if(handle->type != File)
        return ERR_ISDIR;
    size_t count = min(length, handle->size - handle->position);
    if(count)
        memcpy(buffer, handle->data + handle->position, count);
    handle->position += count;
    return count;
}

static off_t rd_seek(fs_handle_t raw, off_t offset, fs_whence_t whence) {
    rd_handle_t* handle = (rd_handle_t*)raw;
    if(handle->type != File)
        return ERR_ISDIR;
    size_t base;
    switch(whence) {
    case Start: base = 0; break;
    case Current: base = handle->position; break;
    case End: base = handle->size; break;
    default: return ERR_INVALID;
    }
    uint64_t distance = offset < 0 ? 0ULL - (uint64_t)offset : (uint64_t)offset;
    if(offset < 0 ? distance > base : distance > handle->size - base)
        return ERR_INVALID;
    handle->position = offset < 0 ? base - distance : base + distance;
    return handle->position;
}

static ssize_t rd_list(fs_handle_t raw, size_t index, fs_dirent_t* entry) {
    rd_handle_t* handle = (rd_handle_t*)raw;
    if(handle->type != Directory)
        return ERR_NOTDIR;
    char const* name;
    rd_entry_status_t status = rd_image_entry(rd, rd_length, index, &name);
    if(status == RdEntryEnd)
        return ERR_EOF;
    if(status != RdEntryOk)
        return ERR_INVALID;
    memcpy(entry->name, name, strlen(name) + 1);
    entry->type = File;
    return 0;
}

static fs_ops_t rd_ops = {
    .fs = &rd_desc, .get = rd_get, .open = rd_open, .close = rd_close,
    .read = rd_read, .seek = rd_seek, .list = rd_list,
};

bool rd_mount(void const* data, size_t length) {
    if(rd)
        return false;
    for(size_t index = 0;; ++index) {
        char const* name;
        rd_entry_status_t status = rd_image_entry(data, length, index, &name);
        if(status == RdEntryEnd)
            break;
        if(status != RdEntryOk || !*name || !strcmp(name, ".") || !strcmp(name, ".."))
            return false;
        for(char const* p = name; *p; ++p)
            if(*p == '/')
                return false;
        for(size_t previous = 0; previous < index; ++previous) {
            char const* other;
            if(rd_image_entry(data, length, previous, &other) != RdEntryOk ||
               !strcmp(name, other))
                return false;
        }
    }
    path_t* path = path_create("/rd", &kheap);
    if(!path)
        return false;
    bool mounted = vfs_mount(path, rd_ops);
    path_destroy(path);
    if(!mounted)
        return false;
    rd = data;
    rd_length = length;
    return true;
}

static void rd_init(void) {
    size_t length;
    void const* data = mboot_find_rd(&length);
    if(!data || !rd_mount(data, length))
        fatal("cannot mount initial ramdisk at /rd\n");
    info("VFS: mounted initial ramdisk at /rd\n");
}

INSTALL_EXTENSION(EXTP_VFS_INIT, rd_init, "rd")
