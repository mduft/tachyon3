/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "rd_image.h"
#include "rd.h"
#include "string.h"

bool rd_image_find(void const* data, size_t length, char const* name,
                   void const** file, size_t* file_size) {
    if(!data || !name || !file || !file_size || length < sizeof(rd_header_t))
        return false;
    rd_header_t const* hdr = data;
    if(hdr->magic != RD_MAGIC || hdr->hdr_size != sizeof(*hdr))
        return false;
    size_t pos = hdr->hdr_size;
    for(uint32_t i = 0; i < hdr->num_files; ++i) {
        if(pos > length || sizeof(rd_file_t) > length - pos)
            return false;
        rd_file_t const* entry = (rd_file_t const*)((uint8_t const*)data + pos);
        if(entry->hdr_size != sizeof(*entry) || entry->start != pos + sizeof(*entry) ||
           entry->start > length || entry->size > length - entry->start)
            return false;
        bool terminated = false;
        for(size_t j = 0; j < sizeof(entry->name); ++j)
            if(!entry->name[j]) { terminated = true; break; }
        if(!terminated)
            return false;
        if(strcmp(entry->name, name) == 0) {
            *file = (uint8_t const*)data + entry->start;
            *file_size = entry->size;
            return true;
        }
        pos = entry->start + entry->size;
    }
    return false;
}
