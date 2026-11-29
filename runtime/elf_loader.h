/* PS2 ELF32 (little endian, MIPS) loader.
 *
 * Used both by the recompiler (to find code to translate) and by the runtime
 * (to map an IRX module or a PS2 executable image into EE memory).
 */
#ifndef M2R_ELF_LOADER_H
#define M2R_ELF_LOADER_H

#include <stdint.h>
#include <stddef.h>
#include "mips_decode.h"

#define ELF_MAX_SEGMENTS 32
#define ELF_MAX_SYMBOLS  65536

typedef struct ElfSegment {
    u32 vaddr;
    u32 filesz;
    u32 memsz;
    u32 offset;
    u32 flags;      /* PF_X=1 PF_W=2 PF_R=4 */
    int executable;
    int writable;
} ElfSegment;

typedef struct ElfSymbol {
    char     name[128];
    u32      value;
    u32      size;
    u32      info;   /* bind<<4 | type */
    u16      shndx;
} ElfSymbol;

typedef struct ElfImage {
    u8*         data;
    size_t      size;
    u32         entry;
    int         is_elf;
    int         machine;      /* EM_MIPS == 8 */
    int         segments_count;
    ElfSegment  segments[ELF_MAX_SEGMENTS];
    int         symbols_count;
    ElfSymbol*  symbols;
    u32         text_lo, text_hi;   /* union of executable segments */
    char        error[256];
} ElfImage;

/* Parse an ELF32 image held in memory. Returns 0 on success.
 * `data` is not copied; it must outlive the ElfImage. */
int elf_parse(ElfImage* img, u8* data, size_t size);

/* Load an image from disk into a heap buffer owned by the image. */
int elf_load_file(ElfImage* img, const char* path);
void elf_free(ElfImage* img);

/* Find a symbol by exact name (returns NULL when absent). */
const ElfSymbol* elf_find_symbol(const ElfImage* img, const char* name);

/* Copy every PT_LOAD segment into a 32-bit EE address space.
 * `write32` receives (ctx, addr, value). */
typedef void (*ElfWrite32Fn)(void* ctx, u32 addr, u32 value);
int elf_map_into(const ElfImage* img, ElfWrite32Fn write32, void* ctx);

#endif /* M2R_ELF_LOADER_H */
