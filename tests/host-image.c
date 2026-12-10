#include "image.h"
#include "rd.h"
#include "rd_image.h"
#include "mem.h"

extern int printf(char const*, ...);

#define CHECK(x) do { if(!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while(0)

static int test_rd(void) {
    uint8_t bytes[256] = {0};
    rd_header_t* hdr = (rd_header_t*)bytes;
    rd_file_t* entry = (rd_file_t*)(bytes + sizeof(*hdr));
    hdr->magic = RD_MAGIC;
    hdr->hdr_size = sizeof(*hdr);
    hdr->num_files = 1;
    entry->hdr_size = sizeof(*entry);
    entry->start = sizeof(*hdr) + sizeof(*entry);
    entry->size = 4;
    entry->name[0] = 'a';
    void const* file;
    size_t size;
    CHECK(rd_image_find(bytes, sizeof(bytes), "a", &file, &size));
    CHECK(file == bytes + entry->start && size == 4);
    char const* name = NULL;
    CHECK(rd_image_entry(bytes, sizeof(bytes), 0, &name) == RdEntryOk);
    CHECK(name == entry->name && name[0] == 'a' && !name[1]);
    CHECK(rd_image_entry(bytes, sizeof(bytes), 1, &name) == RdEntryEnd);
    CHECK(name == entry->name);
    CHECK(rd_image_entry(bytes, entry->start + 3, 0, &name) == RdEntryInvalid);
    CHECK(!rd_image_find(bytes, entry->start + 3, "a", &file, &size));
    entry->start++;
    CHECK(!rd_image_find(bytes, sizeof(bytes), "a", &file, &size));
    entry->start--;
    memset(entry->name, 'x', sizeof(entry->name));
    CHECK(rd_image_entry(bytes, sizeof(bytes), 0, &name) == RdEntryInvalid);
    CHECK(!rd_image_find(bytes, sizeof(bytes), "a", &file, &size));
    entry->name[63] = 0;
    CHECK(rd_image_entry(bytes, sizeof(bytes), 0, &name) == RdEntryOk);
    CHECK(name[62] == 'x' && !name[63]);
    rd_file_t* second = (rd_file_t*)(bytes + entry->start + entry->size);
    hdr->num_files = 2;
    second->hdr_size = sizeof(*second);
    second->start = entry->start + entry->size + sizeof(*second);
    second->size = 0;
    second->name[0] = 'b';
    CHECK(rd_image_entry(bytes, sizeof(bytes), 1, &name) == RdEntryOk);
    CHECK(name == second->name && name[0] == 'b');
    CHECK(rd_image_entry(bytes, sizeof(bytes), 2, &name) == RdEntryEnd);
    second->size = sizeof(bytes);
    CHECK(rd_image_entry(bytes, sizeof(bytes), 1, &name) == RdEntryInvalid);
    CHECK(name == second->name);
    hdr->num_files = 0;
    CHECK(rd_image_entry(bytes, sizeof(bytes), 0, &name) == RdEntryEnd);
    hdr->magic = 0;
    CHECK(rd_image_entry(bytes, sizeof(bytes), 0, &name) == RdEntryInvalid);
    return 0;
}

static int test_bundle(void) {
    static uint8_t bytes[0x3050];
    bundle_header_t* bundle = (bundle_header_t*)bytes;
    bundle->magic = BUNDLE_MAGIC;
    bundle->version = BUNDLE_VERSION;
    bundle->abi = USER_ABI_VERSION;
    bundle->image_offset = sizeof(*bundle);
    bundle->image_size = 0x3000;
    bundle->name[0] = 'a';
    elf_header_t* elf = (elf_header_t*)(bytes + bundle->image_offset);
    elf->ident[0] = 0x7f; elf->ident[1] = 'E'; elf->ident[2] = 'L'; elf->ident[3] = 'F';
    elf->ident[4] = 2; elf->ident[5] = 1; elf->ident[6] = 1;
    elf->type = 2; elf->machine = 62; elf->version = 1;
    elf->entry = APP_IMAGE_START;
    elf->ehsize = sizeof(*elf);
    elf->phoff = sizeof(*elf);
    elf->phentsize = sizeof(elf_program_t);
    elf->phnum = 2;
    elf_program_t* p = (elf_program_t*)((uint8_t*)elf + elf->phoff);
    p[0].type = 1; p[0].flags = 5; p[0].offset = 0x1000;
    p[0].vaddr = APP_IMAGE_START; p[0].filesz = 16; p[0].memsz = 16; p[0].align = 0x1000;
    p[1].type = 1; p[1].flags = 6; p[1].offset = 0x2000;
    p[1].vaddr = APP_IMAGE_START + 0x1000; p[1].filesz = 4; p[1].memsz = 0x1000; p[1].align = 0x1000;
    app_image_t image;
    CHECK(app_image_validate(bytes, sizeof(bytes), &image));
    CHECK(image.elf->entry == APP_IMAGE_START);
    CHECK(!app_image_validate(bytes, sizeof(*bundle) - 1, &image));
    bundle->abi++;
    CHECK(!app_image_validate(bytes, sizeof(bytes), &image));
    bundle->abi--;
    bundle->image_size = 0xffffffffu;
    CHECK(!app_image_validate(bytes, sizeof(bytes), &image));
    bundle->image_size = 0x3000;
    elf->entry = p[1].vaddr;
    CHECK(!app_image_validate(bytes, sizeof(bytes), &image));
    elf->entry = p[0].vaddr;
    p[1].vaddr = p[0].vaddr;
    CHECK(!app_image_validate(bytes, sizeof(bytes), &image));
    p[1].vaddr = APP_IMAGE_END - 0x1000;
    p[1].memsz = 0x1001;
    CHECK(!app_image_validate(bytes, sizeof(bytes), &image));
    p[1].memsz = 0x1000;
    p[1].flags = 7;
    CHECK(!app_image_validate(bytes, sizeof(bytes), &image));
    p[1].flags = 6;
    p[1].filesz = 0x1001;
    CHECK(!app_image_validate(bytes, sizeof(bytes), &image));
    return 0;
}

int main(void) {
    if(test_rd() || test_bundle())
        return 1;
    printf("Image validation tests passed\n");
    return 0;
}
