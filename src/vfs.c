/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */
#include "vfs.h"
#include "extp.h"
#include "log.h"
#include "kheap.h"
#include "string.h"
#include "mem.h"

typedef struct vfs_mount {
    struct vfs_mount* next;
    path_t* path;
    fs_ops_t ops;
    size_t references;
} vfs_mount_t;

static vfs_mount_t* mounts;

static path_t* kernel_path(path_t* path, size_t first) {
    path_t copy = *path;
    copy.heap = &kheap;
    return path_copy(&copy, first);
}

static bool prefix(path_t const* parent, path_t const* child) {
    if(parent->count > child->count)
        return false;
    for(size_t i = 0; i < parent->count; ++i)
        if(strcmp(parent->components[i], child->components[i]))
            return false;
    return true;
}

static vfs_mount_t* resolve(path_t* path) {
    vfs_mount_t* best = NULL;
    for(vfs_mount_t* mount = mounts; mount; mount = mount->next)
        if(prefix(mount->path, path) && (!best || mount->path->count > best->path->count))
            best = mount;
    return best;
}

static bool virtual_directory(path_t* path) {
    if(!path->count)
        return true;
    for(vfs_mount_t* mount = mounts; mount; mount = mount->next)
        if(path->count < mount->path->count && prefix(path, mount->path))
            return true;
    return false;
}

static void vfs_init_extp(char const* tag, extp_func_t cb, char const* desc) {
    if(cb) {
        debug("VFS: init %s\n", desc);
        cb();
    }
}

void vfs_init(void) {
    extp_iterate(EXTP_VFS_INIT, vfs_init_extp);
}

bool vfs_mount(path_t* path, fs_ops_t ops) {
    if(!path || !ops.fs || !ops.get || !ops.open || !ops.close)
        return false;
    for(size_t i = 0; i < path->count; ++i)
        if(!*path->components[i] || strlen(path->components[i]) >= sizeof(((fs_dirent_t*)0)->name))
            return false;
    for(vfs_mount_t* mount = mounts; mount; mount = mount->next)
        if(mount->path->count == path->count && prefix(mount->path, path))
            return false;
    vfs_mount_t* mount = kheap_alloc(sizeof(*mount));
    if(!mount)
        return false;
    mount->path = kernel_path(path, 0);
    if(!mount->path) {
        kheap_free(mount);
        return false;
    }
    mount->ops = ops;
    mount->references = 0;
    mount->next = mounts;
    mounts = mount;
    return true;
}

bool vfs_unmount(path_t* path) {
    if(!path)
        return false;
    vfs_mount_t** link = &mounts;
    while(*link && ((*link)->path->count != path->count || !prefix(path, (*link)->path)))
        link = &(*link)->next;
    if(!*link)
        return true;
    vfs_mount_t* mount = *link;
    if(mount->references)
        return false;
    for(vfs_mount_t* child = mounts; child; child = child->next)
        if(child != mount && prefix(path, child->path))
            return false;
    *link = mount->next;
    path_destroy(mount->path);
    kheap_free(mount);
    return true;
}

ssize_t vfs_open_result(path_t* path, vfs_handle_t** result) {
    if(!path || !result)
        return ERR_INVALID;
    vfs_mount_t* mount = resolve(path);
    path_t* relative = kernel_path(path, mount ? mount->path->count : 0);
    if(!relative)
        return ERR_NOMEM;
    ssize_t status = ERR_NOTFOUND;
    fs_obj_t fso = { .type = Directory, .path = relative };
    fs_handle_t underlying = NO_HANDLE;
    if(mount && mount->ops.get(relative, &fso)) {
        underlying = mount->ops.open(relative, ReadOnly);
        if(underlying == NO_HANDLE) {
            status = ERR_NOMEM;
            goto failed;
        }
    } else if(virtual_directory(path)) {
        mount = NULL;
        fso.type = Directory;
    } else {
        goto failed;
    }
    vfs_handle_t* handle = kheap_alloc(sizeof(*handle));
    vfs_obj_t* obj = kheap_alloc(sizeof(*obj));
    path_t* copy = kernel_path(path, 0);
    if(!handle || !obj || !copy) {
        status = ERR_NOMEM;
        kheap_free(handle);
        kheap_free(obj);
        path_destroy(copy);
        if(mount)
            mount->ops.close(underlying);
        goto failed;
    }
    fso.path = relative;
    *obj = (vfs_obj_t){ .fso = fso, .vpath = copy, .ops = mount ? &mount->ops : NULL };
    *handle = (vfs_handle_t){ .obj = obj, .handle = underlying, .mount = mount };
    if(mount)
        ++mount->references;
    *result = handle;
    return 0;
failed:
    path_destroy(relative);
    return status;
}

vfs_handle_t* vfs_open(path_t* path) {
    vfs_handle_t* handle = NULL;
    (void)vfs_open_result(path, &handle);
    return handle;
}

void vfs_close(vfs_handle_t* handle) {
    if(!handle)
        return;
    if(handle->mount) {
        handle->obj->ops->close(handle->handle);
        --handle->mount->references;
    }
    path_destroy(handle->obj->fso.path);
    path_destroy(handle->obj->vpath);
    kheap_free(handle->obj);
    kheap_free(handle);
}

static ssize_t physical_entry(vfs_handle_t* handle, size_t index, fs_dirent_t* entry) {
    return handle->mount && handle->obj->ops->list ?
        handle->obj->ops->list(handle->handle, index, entry) : ERR_EOF;
}

ssize_t vfs_list_entry(vfs_handle_t* handle, size_t index, fs_dirent_t* entry) {
    if(!handle || !entry)
        return ERR_INVALID;
    if(handle->obj->fso.type != Directory)
        return ERR_NOTDIR;
    fs_dirent_t result;
    size_t count = 0;
    for(;; ++count) {
        ssize_t status = physical_entry(handle, count, &result);
        if(status == ERR_EOF)
            break;
        if(status < 0)
            return status;
        if(count == index) {
            *entry = result;
            return 0;
        }
    }
    path_t* path = handle->obj->vpath;
    for(vfs_mount_t* mount = mounts; mount; mount = mount->next) {
        if(mount->path->count <= path->count || !prefix(path, mount->path))
            continue;
        char const* name = mount->path->components[path->count];
        bool duplicate = false;
        for(vfs_mount_t* previous = mounts; previous != mount; previous = previous->next)
            if(previous->path->count > path->count && prefix(path, previous->path) &&
               !strcmp(previous->path->components[path->count], name))
                duplicate = true;
        for(size_t i = 0; !duplicate; ++i) {
            ssize_t status = physical_entry(handle, i, &result);
            if(status == ERR_EOF)
                break;
            if(status < 0)
                return status;
            if(!strcmp(result.name, name))
                duplicate = true;
        }
        if(duplicate)
            continue;
        if(count++ == index) {
            if(strlen(name) >= sizeof(result.name))
                return ERR_INVALID;
            memcpy(result.name, name, strlen(name) + 1);
            result.type = Directory;
            *entry = result;
            return 0;
        }
    }
    return ERR_EOF;
}

void vfs_list_free(path_t** paths) {
    if(!paths)
        return;
    for(size_t i = 0; paths[i]; ++i)
        path_destroy(paths[i]);
    kheap_free(paths);
}

path_t** vfs_list(path_t* path) {
    vfs_handle_t* handle = vfs_open(path);
    if(!handle)
        return NULL;
    path_t** paths = kheap_alloc(sizeof(*paths));
    if(!paths) {
        vfs_close(handle);
        return NULL;
    }
    paths[0] = NULL;
    for(size_t index = 0;; ++index) {
        fs_dirent_t entry;
        ssize_t status = vfs_list_entry(handle, index, &entry);
        if(status == ERR_EOF) {
            vfs_close(handle);
            return paths;
        }
        if(status < 0 || index > (size_t)-1 / sizeof(*paths) - 2)
            break;
        path_t** grown = kheap_realloc(paths, (index + 2) * sizeof(*paths));
        if(!grown)
            break;
        paths = grown;
        paths[index] = path_child(handle->obj->vpath, entry.name);
        paths[index + 1] = NULL;
        if(!paths[index])
            break;
    }
    vfs_close(handle);
    vfs_list_free(paths);
    return NULL;
}

ssize_t vfs_read(vfs_handle_t* handle, void* buffer, size_t len) {
    if(!handle || (!buffer && len))
        return ERR_INVALID;
    if(handle->obj->fso.type == Directory)
        return ERR_ISDIR;
    return handle->obj->ops && handle->obj->ops->read ?
        handle->obj->ops->read(handle->handle, buffer, len) : ERR_UNKNOWN;
}

ssize_t vfs_write(vfs_handle_t* handle, void* buffer, size_t len) {
    if(!handle || (!buffer && len))
        return ERR_INVALID;
    return ERR_READONLY;
}

off_t vfs_seek(vfs_handle_t* handle, off_t offset, fs_whence_t whence) {
    if(!handle)
        return ERR_INVALID;
    if(handle->obj->fso.type == Directory)
        return ERR_ISDIR;
    return handle->obj->ops && handle->obj->ops->seek ?
        handle->obj->ops->seek(handle->handle, offset, whence) : ERR_UNKNOWN;
}

bool vfs_mkdir(path_t* path) {
    /* The current VFS opens filesystems read-only. */
    return false;
}
