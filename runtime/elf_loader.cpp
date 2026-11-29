#include "elf_loader.h"
#include "log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EI_NIDENT 16
#define PT_LOAD   1
#define PF_X      1
#define PF_W      2
#define SHT_SYMTAB 2
#define STT_FUNC  2

typedef struct {
    u8  e_ident[EI_NIDENT];
    u16 e_type, e_machine;
    u32 e_version, e_entry, e_phoff, e_shoff, e_flags;
    u16 e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx;
} Elf32Ehdr;

typedef struct {
    u32 p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align;
} Elf32Phdr;

typedef struct {
    u32 sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size, sh_link, sh_info, sh_addralign, sh_entsize;
} Elf32Shdr;

typedef struct {
    u32 st_name, st_value, st_size;
    u8  st_info, st_other;
    u16 st_shndx;
} Elf32Sym;

static u16 rd16(const u8* p) { return (u16)(p[0] | (p[1] << 8)); }
static u32 rd32(const u8* p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

int elf_parse(ElfImage* img, u8* data, size_t size)
{
    memset(img, 0, sizeof(*img));
    img->data = data;
    img->size = size;

    if (!data || size < sizeof(Elf32Ehdr)) {
        snprintf(img->error, sizeof(img->error), "file too small for an ELF32 header");
        return -1;
    }
    if (memcmp(data, "\x7F" "ELF", 4) != 0) {
        snprintf(img->error, sizeof(img->error), "not an ELF image");
        return -1;
    }
    if (data[4] != 1) { /* ELFCLASS32 */
        snprintf(img->error, sizeof(img->error), "not a 32-bit ELF (class %d)", data[4]);
        return -1;
    }
    if (data[5] != 1) { /* little endian */
        snprintf(img->error, sizeof(img->error), "not a little-endian ELF (data %d)", data[5]);
        return -1;
    }

    Elf32Ehdr eh;
    eh.e_machine  = rd16(data + 18);
    eh.e_entry    = rd32(data + 24);
    eh.e_phoff    = rd32(data + 28);
    eh.e_shoff    = rd32(data + 32);
    eh.e_phentsize= rd16(data + 42);
    eh.e_phnum    = rd16(data + 44);
    eh.e_shentsize= rd16(data + 46);
    eh.e_shnum    = rd16(data + 48);

    img->is_elf   = 1;
    img->machine  = eh.e_machine;
    img->entry    = eh.e_entry;
    img->text_lo  = 0xFFFFFFFFu;
    img->text_hi  = 0;

    if (eh.e_machine != 8) { /* EM_MIPS */
        snprintf(img->error, sizeof(img->error), "unexpected ELF machine %d (expected 8 = MIPS)", eh.e_machine);
        return -1;
    }

    /* Program headers -> loadable segments. */
    if (eh.e_phoff && eh.e_phnum && eh.e_phoff + (u32)eh.e_phnum * 32 <= size) {
        for (unsigned i = 0; i < eh.e_phnum && img->segments_count < ELF_MAX_SEGMENTS; i++) {
            const u8* p = data + eh.e_phoff + i * 32;
            Elf32Phdr ph;
            ph.p_type   = rd32(p + 0);
            ph.p_offset = rd32(p + 4);
            ph.p_vaddr  = rd32(p + 8);
            ph.p_filesz = rd32(p + 16);
            ph.p_memsz  = rd32(p + 20);
            ph.p_flags  = rd32(p + 24);
            if (ph.p_type != PT_LOAD || ph.p_memsz == 0) continue;
            if (ph.p_offset > size) continue;

            ElfSegment* s = &img->segments[img->segments_count++];
            s->vaddr      = ph.p_vaddr;
            s->filesz     = ph.p_filesz;
            s->memsz      = ph.p_memsz;
            s->offset     = ph.p_offset;
            s->flags      = ph.p_flags;
            s->executable = (ph.p_flags & PF_X) != 0;
            s->writable   = (ph.p_flags & PF_W) != 0;

            if (s->executable && s->filesz) {
                u32 lo = s->vaddr, hi = s->vaddr + s->filesz;
                if (lo < img->text_lo) img->text_lo = lo;
                if (hi > img->text_hi) img->text_hi = hi;
            }
        }
    }

    /* Symbol table (if the dump still carries one - stripped retail ELFs do not). */
    if (eh.e_shoff && eh.e_shnum && eh.e_shoff + (u32)eh.e_shnum * 40 <= size) {
        u32 symtab_off = 0, symtab_size = 0, strtab_off = 0, strtab_size = 0;
        for (unsigned i = 0; i < eh.e_shnum; i++) {
            const u8* p = data + eh.e_shoff + i * 40;
            Elf32Shdr sh;
            sh.sh_type    = rd32(p + 4);
            sh.sh_offset  = rd32(p + 16);
            sh.sh_size    = rd32(p + 20);
            sh.sh_link    = rd32(p + 24);
            sh.sh_entsize = rd32(p + 36);
            if (sh.sh_type == SHT_SYMTAB && sh.sh_entsize == 16) {
                symtab_off = sh.sh_offset;
                symtab_size = sh.sh_size;
                u32 link = sh.sh_link;
                if (link < eh.e_shnum) {
                    const u8* sp = data + eh.e_shoff + link * 40;
                    strtab_off  = rd32(sp + 16);
                    strtab_size = rd32(sp + 20);
                }
            }
        }
        if (symtab_off && symtab_size && strtab_off && strtab_off + strtab_size <= size) {
            u32 count = symtab_size / 16;
            if (count > ELF_MAX_SYMBOLS) count = ELF_MAX_SYMBOLS;
            img->symbols = (ElfSymbol*)calloc(count ? count : 1, sizeof(ElfSymbol));
            if (img->symbols) {
                for (u32 i = 0; i < count; i++) {
                    const u8* p = data + symtab_off + i * 16;
                    Elf32Sym sym;
                    sym.st_name  = rd32(p + 0);
                    sym.st_value = rd32(p + 4);
                    sym.st_size  = rd32(p + 8);
                    sym.st_info  = p[12];
                    sym.st_shndx = rd16(p + 14);
                    if (sym.st_name >= strtab_size) continue;
                    const char* name = (const char*)(data + strtab_off + sym.st_name);
                    size_t n = strnlen(name, strtab_size - sym.st_name);
                    if (n == 0 || n >= sizeof(img->symbols[0].name)) continue;
                    ElfSymbol* out = &img->symbols[img->symbols_count++];
                    memcpy(out->name, name, n);
                    out->name[n] = 0;
                    out->value   = sym.st_value;
                    out->size    = sym.st_size;
                    out->info    = sym.st_info;
                    out->shndx   = sym.st_shndx;
                }
            }
        }
    }

    if (img->segments_count == 0) {
        snprintf(img->error, sizeof(img->error), "no loadable segments");
        return -1;
    }
    if (img->text_hi <= img->text_lo) {
        /* No executable segment flagged; fall back to the first loadable one. */
        img->text_lo = img->segments[0].vaddr;
        img->text_hi = img->segments[0].vaddr + img->segments[0].filesz;
    }
    return 0;
}

int elf_load_file(ElfImage* img, const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f) {
        memset(img, 0, sizeof(*img));
        snprintf(img->error, sizeof(img->error), "cannot open %s", path);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0) {
        fclose(f);
        memset(img, 0, sizeof(*img));
        snprintf(img->error, sizeof(img->error), "%s is empty", path);
        return -1;
    }
    u8* buf = (u8*)malloc((size_t)len);
    if (!buf) {
        fclose(f);
        memset(img, 0, sizeof(*img));
        snprintf(img->error, sizeof(img->error), "out of memory reading %s", path);
        return -1;
    }
    size_t got = fread(buf, 1, (size_t)len, f);
    fclose(f);
    if (got != (size_t)len) {
        free(buf);
        memset(img, 0, sizeof(*img));
        snprintf(img->error, sizeof(img->error), "short read on %s", path);
        return -1;
    }
    int rc = elf_parse(img, buf, (size_t)len);
    if (rc != 0) {
        free(buf);
        img->data = NULL;
    }
    return rc;
}

void elf_free(ElfImage* img)
{
    if (!img) return;
    free(img->data);
    free(img->symbols);
    memset(img, 0, sizeof(*img));
}

const ElfSymbol* elf_find_symbol(const ElfImage* img, const char* name)
{
    for (int i = 0; i < img->symbols_count; i++) {
        if (strcmp(img->symbols[i].name, name) == 0) return &img->symbols[i];
    }
    return NULL;
}

int elf_map_into(const ElfImage* img, ElfWrite32Fn write32, void* ctx)
{
    for (int i = 0; i < img->segments_count; i++) {
        const ElfSegment* s = &img->segments[i];
        if (!s->filesz) continue;
        if (s->offset + s->filesz > img->size) {
            LOGE("segment %d extends past end of file", i);
            return -1;
        }
        const u8* src = img->data + s->offset;
        u32 addr = s->vaddr;
        u32 words = s->filesz / 4;
        for (u32 w = 0; w < words; w++) {
            write32(ctx, addr, rd32(src + w * 4));
            addr += 4;
        }
        /* Tail bytes. */
        for (u32 b = words * 4; b < s->filesz; b++) {
            u32 a = s->vaddr + b;
            u32 word = 0;
            for (u32 k = 0; k < 4; k++) {
                u32 off = (b & ~3u) + k;
                if (off < s->filesz) word |= (u32)src[off] << (8 * k);
            }
            write32(ctx, a & ~3u, word);
        }
        LOGD("mapped segment %d: vaddr=%08X filesz=%u memsz=%u %s", i, s->vaddr,
             s->filesz, s->memsz, s->executable ? "(exec)" : "");
    }
    return 0;
}
