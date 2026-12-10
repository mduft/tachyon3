/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */
#include "path.h"
#include "string.h"
#include "mem.h"

void path_destroy(path_t* path) {
    if(!path)
        return;
    for(size_t i = 0; i < path->count; ++i)
        heap_free(path->heap, path->components[i]);
    heap_free(path->heap, path->components);
    heap_free(path->heap, path);
}

path_t* path_create(char const* text, heap_t* heap) {
    if(!text || text[0] != '/' || !heap)
        return NULL;
    size_t capacity = 1;
    for(char const* p = text; *p; ++p)
        if(*p == '/')
            ++capacity;
    if(capacity > (size_t)-1 / sizeof(char*))
        return NULL;
    path_t* path = heap_alloc(heap, sizeof(*path));
    if(!path)
        return NULL;
    *path = (path_t){ .heap = heap };
    path->components = heap_alloc(heap, capacity * sizeof(char*));
    if(!path->components) {
        path_destroy(path);
        return NULL;
    }
    char const* p = text;
    while(*p) {
        while(*p == '/')
            ++p;
        char const* start = p;
        while(*p && *p != '/')
            ++p;
        size_t length = p - start;
        if(!length || (length == 1 && start[0] == '.'))
            continue;
        if(length == 2 && start[0] == '.' && start[1] == '.') {
            if(path->count)
                heap_free(heap, path->components[--path->count]);
            continue;
        }
        char* component = heap_alloc(heap, length + 1);
        if(!component) {
            path_destroy(path);
            return NULL;
        }
        memcpy(component, start, length);
        component[length] = 0;
        path->components[path->count++] = component;
    }
    return path;
}

char* path_string(path_t* path) {
    if(!path || !path->heap || (path->count && !path->components))
        return NULL;
    size_t length = path->count ? 0 : 1;
    for(size_t i = 0; i < path->count; ++i) {
        size_t component = strlen(path->components[i]);
        if(component >= (size_t)-1 - length - 1)
            return NULL;
        length += component + 1;
    }
    char* text = heap_alloc(path->heap, length + 1);
    if(!text)
        return NULL;
    size_t pos = 0;
    if(!path->count)
        text[pos++] = '/';
    for(size_t i = 0; i < path->count; ++i) {
        text[pos++] = '/';
        size_t component = strlen(path->components[i]);
        memcpy(text + pos, path->components[i], component);
        pos += component;
    }
    text[pos] = 0;
    return text;
}

path_t* path_copy(path_t const* path, size_t first) {
    if(!path || first > path->count)
        return NULL;
    path_t slice = *path;
    slice.count -= first;
    slice.components += first;
    char* text = path_string(&slice);
    if(!text)
        return NULL;
    path_t* copy = path_create(text, path->heap);
    heap_free(path->heap, text);
    return copy;
}

path_t* path_child(path_t const* path, char const* name) {
    if(!path || !name || !*name || !strcmp(name, ".") || !strcmp(name, ".."))
        return NULL;
    for(char const* p = name; *p; ++p)
        if(*p == '/')
            return NULL;
    path_t* copy = path_copy(path, 0);
    if(!copy)
        return NULL;
    char** components = heap_realloc(copy->heap, copy->components,
                                      (copy->count + 1) * sizeof(char*));
    if(!components) {
        path_destroy(copy);
        return NULL;
    }
    copy->components = components;
    char* component = heap_alloc(copy->heap, strlen(name) + 1);
    if(!component) {
        path_destroy(copy);
        return NULL;
    }
    memcpy(component, name, strlen(name) + 1);
    copy->components[copy->count++] = component;
    return copy;
}
