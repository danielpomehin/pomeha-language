/* elf.c — ELF64 SysV image writer for the Linux target: layout, the one
   fixup patch pass, and serialization (docs/backend.md §2 steps 2–4, §7.1).
   This file also holds the Linux descriptor values; per the deviation note
   in codegen.h it plays the role architecture.md §2 assigns to
   src/target_linux.c (descriptor + ELF64 writer + entry contract).
   Writes nothing to disk: main.c owns the file IO around the image. */

#include "codegen.h"

/* static image block of this file (docs/ast.md §10.1 pattern) */
#define ELF_IMAGE_BYTES 67108864uLL        /* 64 MiB */
static _Alignas(8) u8 elf_image_mem[ELF_IMAGE_BYTES];

/* Linux x86_64 descriptor values (docs/backend.md §7.3): integer arguments
   1-6 in RDI RSI RDX RCX R8 R9, return in RAX, nonvolatile integers
   RBX R12-R15 (fixed push order: R15 down to R12, then RBX), no shadow
   space, stack arguments at [RSP+8] at callee entry, 16-byte stack
   alignment, no red zone (RBP excluded from every pool, backend.md §4) */
const Target target_linux = {
    "linux",
    { RG_RDI, RG_RSI, RG_RDX, RG_RCX, RG_R8, RG_R9 }, 6,
    RG_RAX,
    { RG_R15, RG_R14, RG_R13, RG_R12, RG_RBX }, 5,
    0, 8, 16, 0
};

#define ELF_BASE       0x400000uLL        /* fixed ET_EXEC base (§7.1) */
#define ELF_SEG_ALIGN  0x1000u
#define ELF_HEADERS    0x1000u   /* ELF header (64) + 3 phdrs (3*56) fit page 0;
                                    .text starts at the next 0x1000 boundary */

static void w16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void w32(u8 *p, u32 v)
{
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static void w64(u8 *p, u64 v)
{
    int i;
    for (i = 0; i < 8; i++) p[i] = (u8)(v >> (8 * i));
}

int elf_write(Codegen *cg, u8 **image, u64 *size, const char **err_msg)
{
    u32 off[SEC_COUNT];            /* file offset of each section's bytes */
    u64 rx_end, data_off, total;   /* u64: two near-4-GiB sections must not wrap */
    u32 i;
    u8 *img = elf_image_mem;

    if (cg->err) {
        if (err_msg) *err_msg = "codegen failed";
        return 1;
    }
    for (i = 0; i < SEC_COUNT; i++)
        if (cg->sec[i].used > 0xFFFFFFFFull - ELF_SEG_ALIGN) {
            if (err_msg) *err_msg = "section too large";
            return 1;
        }

    /* ---- layout (§7.1): ELF header + 3 phdrs + .text + .rodata share the
       first R+X segment, contiguous; .data starts at the next 0x1000
       boundary in both file and memory; p_vaddr = 0x400000 + p_offset ---- */
    off[SEC_TEXT] = ELF_HEADERS;
    off[SEC_RODATA] = off[SEC_TEXT] + (u32)cg->sec[SEC_TEXT].used;
    rx_end = (u64)off[SEC_RODATA] + cg->sec[SEC_RODATA].used;
    data_off = (rx_end + ELF_SEG_ALIGN - 1) / ELF_SEG_ALIGN * ELF_SEG_ALIGN;
    total = data_off + cg->sec[SEC_DATA].used;

    if (total > (u64)ELF_IMAGE_BYTES) {
        if (err_msg) *err_msg = "image too large";
        return 1;
    }
    off[SEC_DATA] = (u32)data_off;   /* fits u32: total passed the check */

    /* ---- section contents (image zeroed first, no .bss anywhere) ----
       the volatile pointer keeps the loop a plain byte loop (no memset
       call: the compiler sources call no C library, architecture.md §2) */
    {
        u8 *volatile zp = img;
        u64 n = total;
        while (n--) *zp++ = 0;
    }
    for (i = 0; i < SEC_COUNT; i++) {
        u32 j;
        for (j = 0; j < (u32)cg->sec[i].used; j++)
            img[off[i] + j] = cg->sec[i].base[j];
    }

    /* ---- the one fixup patch pass (backend.md §3.3): REL32_BR and
       REL32_RIP are self-relative and identical to pe.c; ABS64 resolves
       statically to the fixed ET_EXEC base — no .reloc on this target ---- */
    for (i = 0; i < cg->nfixups; i++) {
        Fixup *f = &cg->fixups[i];
        u64 site_va, target_va, value;
        u8 *at;
        if (!cg->labels[f->label].defined) {
            if (err_msg) *err_msg = "undefined label at patch time";
            return 1;
        }
        site_va = ELF_BASE + off[f->sec] + f->off;
        target_va = ELF_BASE + off[cg->labels[f->label].sec] +
                    cg->labels[f->label].off;
        at = img + off[f->sec] + f->off;
        if (f->kind == FX_ABS64) {
            w64(at, target_va + f->addend);
        } else if (f->kind == FX_REL32_RIP) {
            value = target_va + f->addend - (site_va + 4);
            w32(at, (u32)value);
        } else {
            value = target_va - (site_va + 4);
            w32(at, (u32)value);
        }
    }

    /* ---- ELF header, 64 bytes, all multi-byte fields little-endian
       (§7.1): no section headers, no symbol tables, no debug data ---- */
    img[0] = 0x7F; img[1] = 'E'; img[2] = 'L'; img[3] = 'F';
    img[4] = 2;                           /* EI_CLASS: ELFCLASS64 */
    img[5] = 1;                           /* EI_DATA: LSB */
    img[6] = 1;                           /* EI_VERSION */
    /* img[7..15] stay zero: §7.1 defines no OSABI or padding content */
    w16(img + 16, 2);                     /* e_type: ET_EXEC */
    w16(img + 18, 62);                    /* e_machine: EM_X86_64 */
    w32(img + 20, 1);                     /* e_version: EV_CURRENT */
    w64(img + 24, ELF_BASE + off[SEC_TEXT] + cg->labels[0].off);  /* e_entry */
    w64(img + 32, 64);                    /* e_phoff */
    w64(img + 40, 0);                     /* e_shoff: no section headers */
    w32(img + 48, 0);                     /* e_flags */
    w16(img + 52, 64);                    /* e_ehsize */
    w16(img + 54, 56);                    /* e_phentsize */
    w16(img + 56, 3);                     /* e_phnum: exactly three */
    w16(img + 58, 0);                     /* e_shentsize */
    w16(img + 60, 0);                     /* e_shnum */
    w16(img + 62, 0);                     /* e_shstrndx */

    /* ---- program headers, exactly three (§7.1) ---- */
    {
        u8 *p = img + 64;
        /* PT_LOAD R+X: ELF header, program headers, .text, .rodata */
        w32(p + 0, 1);                    /* p_type: PT_LOAD */
        w32(p + 4, 5);                    /* p_flags: R + X */
        w64(p + 8, 0);                    /* p_offset: covers the header page */
        w64(p + 16, ELF_BASE);            /* p_vaddr = 0x400000 + p_offset */
        w64(p + 24, ELF_BASE);            /* p_paddr = p_vaddr (fixed image) */
        w64(p + 32, rx_end);              /* p_filesz */
        w64(p + 40, rx_end);              /* p_memsz = p_filesz (no .bss) */
        w64(p + 48, ELF_SEG_ALIGN);       /* p_align */
        /* PT_LOAD R+W: .data */
        p += 56;
        w32(p + 0, 1);
        w32(p + 4, 6);                    /* p_flags: R + W */
        w64(p + 8, data_off);
        w64(p + 16, ELF_BASE + data_off);
        w64(p + 24, ELF_BASE + data_off);
        w64(p + 32, cg->sec[SEC_DATA].used);
        w64(p + 40, cg->sec[SEC_DATA].used);   /* p_filesz = p_memsz */
        w64(p + 48, ELF_SEG_ALIGN);
        /* PT_GNU_STACK: non-executable stack, all other fields 0 */
        p += 56;
        w32(p + 0, 0x6474E551u);
        w32(p + 4, 6);
    }

    if (image) *image = img;
    if (size) *size = total;
    return 0;
}
