/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#pragma once

#include "fs.h"

struct _tag_process_t;

/**
 * @file
 * VFS operations require a shared-kernel scope across the complete call.
 * Callers own handles and must serialize concurrent use of each handle.
 * Open handles retain their mount; copied paths live on the kernel heap.
 */

/**
 * Describes a single VFS object, which wraps around a filesystem
 * relative object that is returned by the relevant fs functions.
 */
typedef struct {
    fs_obj_t fso;       /**< the filesystem relative object */
    path_t* vpath;      /**< the VFS (complete) path to the object */
    fs_ops_t* ops;      /**< filesystem operations applicable for this and all children. */
} vfs_obj_t;

/**
 * Describes a handle to a VFS object that has been opened with vfs_open
 */
typedef struct {
    vfs_obj_t* obj;     /**< the original vfs object */
    fs_handle_t handle; /**< the underlying filesystem's handle */
    struct vfs_mount* mount; /**< Private mount reference; prevents unmount while open. */
} vfs_handle_t;

/**
 * initializes the virtual file system
 */
void vfs_init();

/**
 * Creates "virtual" nodes in the VFS, that will be represented as empty
 * directories. These nodes server the purpose to be able to mount
 * arbitrary filesystems to locations that do not normally exist in any
 * of the physical filesystems.
 *
 * @param path the path to create. the final part of the path must not
 *             exist yet.
 * @return true on success, false otherwise.
 */
//bool vfs_mkvirtual(path_t* path); TODO: need this?

/**
 * Mount a filesystem at an absolute, normalized path. Missing ancestors
 * become virtual directories. A duplicate mount is rejected.
 * The path and ops are copied; the filesystem descriptor and callbacks must
 * outlive the mount.
 * All VFS operations require a shared-kernel scope; caller owns handles and
 * must serialize their use. Filesystem callbacks run under the same scope.
 *
 * @param path the path where to mount the filesystem
 * @param ops the filesystem description, contains all operations and info.
 * @return true on success, false otherwise.
 */
bool vfs_mount(path_t* path, fs_ops_t ops);

/**
 * Unmounts the filesystem mounted at the given path, if there is one.
 *
 * @param path path to the filesystem mount to unmount
 * @return true on success, false otherwise. If there was no filesystem
 *         present, true is returned. Open handles or descendant mounts
 *         prevent unmount.
 */
bool vfs_unmount(path_t* path);

/**
 * Lists available children of the given path
 *
 * @param path the path to query
 * @return owned NULL-terminated array of absolute child paths, including
 *         virtual mount nodes; NULL on error. Free with vfs_list_free().
 */
path_t** vfs_list(path_t* path);

/** Free a listing and every path it owns. Accepts NULL. */
void vfs_list_free(path_t** paths);

/**
 * Get a child of an open directory in filesystem order, followed by mount
 * nodes not already present. Directory changes may invalidate indices.
 * @param handle borrowed open directory handle.
 * @param index zero-based child index.
 * @param entry receives one child on success, unchanged on failure.
 * @return 0, ERR_EOF at end, ERR_NOTDIR, or a filesystem error.
 */
ssize_t vfs_list_entry(vfs_handle_t* handle, size_t index, fs_dirent_t* entry);

/**
 * Open read-only, including directories and virtual mount ancestors.
 *
 * @param path the path of the file to open
 * @return owned handle, or NULL on error. Release with vfs_close().
 */
vfs_handle_t* vfs_open(path_t* path);

/**
 * Open read-only with an explicit error result.
 * @param path borrowed normalized absolute path.
 * @param handle receives an owned handle on success only.
 * @return 0, ERR_NOTFOUND, ERR_INVALID, or ERR_NOMEM.
 */
ssize_t vfs_open_result(path_t* path, vfs_handle_t** handle);

/**
 * Closes a previously opened file
 *
 * @param handle owned handle to release, including its paths; accepts NULL.
 */
void vfs_close(vfs_handle_t* handle);

/**
 * Reads from a previously opened file.
 *
 * @param handle the handle to the file to read from.
 * @param buffer a buffer of size len (at least) that will be filled.
 * @param len the maximum length to read from the file.
 * @return number of bytes read (zero at EOF), or a negative ERR_* code.
 */
ssize_t vfs_read(vfs_handle_t* handle, void* buffer, size_t len);

/**
 * Writes to a previously opened file.
 *
 * @param handle the handle to the file to write to.
 * @param buffer a buffer of size len (at least) that will be read from.
 * @param len the amount of bytes to read from buffer and write to the file.
 * @return ERR_READONLY for a valid request; this VFS currently opens read-only.
 */
ssize_t vfs_write(vfs_handle_t* handle, void* buffer, size_t len);

/**
 * Position the cursor in a file to a certain offset. Subsequent read/write
 * operations will read/write from/to this position.
 *
 * @param handle the file handle to modify
 * @param offset the offset from whence to position to.
 * @param whence base for calculating the offset.
 * @return the new nonnegative position, or a negative ERR_* code.
 */
off_t vfs_seek(vfs_handle_t* handle, off_t offset, fs_whence_t whence);

/**
 * Creates the given directory in the underlying filesystem for the given
 * path.
 *
 * @param path the path to create
 * @return false; directory creation is not supported by the read-only VFS.
 */
bool vfs_mkdir(path_t*);

/**
 * Close every user VFS handle owned by a process during teardown.
 * Call under kernel ownership after its threads have been removed.
 * @param process dying process; no handle may be used afterward.
 */
void vfs_process_destroy(struct _tag_process_t* process);

