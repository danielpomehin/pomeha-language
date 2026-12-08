/* pe.c — PE32+ image writer for the UEFI target: layout, the one fixup
   patch pass, and serialization (docs/backend.md §2 steps 2–4, §6.1).
   This file also holds the UEFI descriptor `target_uefi` (architecture.md §2:
   descriptor and writer together; main.c picks one by --target).
   Writes nothing to disk: main.c owns the file IO around the image. */

#include "codegen.h"

/* static image block of this file (docs/ast.md §10.1 pattern) */
#define PE_IMAGE_BYTES 67108864uLL        /* 64 MiB */
static _Alignas(8) u8 pe_image_mem[PE_IMAGE_BYTES];

/* ABS64 patch-site scratch: one RVA per DIR64 relocation entry */
#define PE_SITE_CAP 1048576u
static u32 pe_site_mem[PE_SITE_CAP];

/* UEFI x86_64 descriptor values (docs/backend.md §6.3): integer arguments
   1-4 in RCX RDX R8 R9, return in RAX, nonvolatile integers RBX RDI RSI
   R12-R15 (fixed push order: R15 down to R12, then RBX, then RSI, RDI),
   32-byte shadow space, stack arguments at [RSP+40] at callee entry,
   16-byte stack alignment, no red zone */
const Target target_uefi = {
    "uefi",
    { RG_RCX, RG_RDX, RG_R8, RG_R9 }, 4,
    RG_RAX,
    { RG_R15, RG_R14, RG_R13, RG_R12, RG_RBX, RG_RSI, RG_RDI }, 7,
    32, 40, 16, 0
};

#define PE_SEC_ALIGN   0x1000u
#define PE_FILE_ALIGN  0x200u
#define PE_IMAGE_BASE  0x10000000u
#define PE_HEADERS     0x200u   /* DOS+PE+COFF+optional+up to 4 section hdrs */

static u32 pe_align(u32 v, u32 a) { return (v + a - 1) / a * a; }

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

/* heapsort of the DIR64 sites: base-relocation blocks need ascending RVAs
   (no C library in the compiler sources, architecture.md §2) */
static void sites_sift(u32 *a, u32 root, u32 n)
{
    for (;;) {
        u32 child = 2 * root + 1, t;
        if (child >= n) return;
        if (child + 1 < n && a[child + 1] > a[child]) child++;
        if (a[root] >= a[child]) return;
        t = a[root]; a[root] = a[child]; a[child] = t;
        root = child;
    }
}

static void sites_sort(u32 *a, u32 n)
{
    u32 i, t;
    if (n < 2) return;
    for (i = n / 2; i-- > 0; )
        sites_sift(a, i, n);
    for (i = n - 1; i > 0; i--) {
        t = a[0]; a[0] = a[i]; a[i] = t;
        sites_sift(a, 0, i);
    }
}

/* one base-relocation block per occupied 4-KB page (backend.md §6.1);
   entries are 2 bytes: type 10 (DIR64) in the high 4 bits, page offset in
   the low 12; blocks are 4-byte aligned. Returns 0 or 1 on overflow. */
static int reloc_build(u8 *buf, u32 cap, const u32 *sites, u32 n, u32 *reloc_size)
{
    u32 used = 0, i = 0, block_start;
    while (i < n) {
        u32 page = sites[i] & ~0xFFFu;
        block_start = used;
        if (used + 8 > cap) return 1;
        w32(buf + used, page);
        w32(buf + used + 4, 0);            /* BlockSize backpatched below */
        used += 8;
        while (i < n && (sites[i] & ~0xFFFu) == page) {
            if (used + 2 > cap) return 1;
            w16(buf + used, (u16)(0xA000u | (sites[i] & 0xFFFu)));
            used += 2;
            i++;
        }
        if ((used - block_start) & 3) {    /* pad the block to 4 bytes */
            if (used + 2 > cap) return 1;
            w16(buf + used, 0);            /* type 0: absolute, no-op */
            used += 2;
        }
        w32(buf + block_start + 4, used - block_start);
    }
    *reloc_size = used;
    return 0;
}

int pe_write(Codegen *cg, u8 **image, u64 *size, const char **err_msg)
{
    u32 rva[SEC_COUNT + 1], raw[SEC_COUNT + 1], rawsz[SEC_COUNT + 1];
    u32 nsec = SEC_COUNT, has_reloc = 0, nabs = 0, nsites = 0, reloc_size = 0;
    u32 i, cursor, sizeof_image, end_rva;
    u8 *img = pe_image_mem;

    if (cg->err) {
        if (err_msg) *err_msg = "codegen failed";
        return 1;
    }
    /* the .reloc section exists exactly when ABS64 fixups exist (§6.1) */
    for (i = 0; i < cg->nfixups; i++)
        if (cg->fixups[i].kind == FX_ABS64) nabs++;
    if (nabs > PE_SITE_CAP) {
        if (err_msg) *err_msg = "too many relocations";
        return 1;
    }
    if (nabs) {
        has_reloc = 1;
        nsec = SEC_COUNT + 1;
    }

    /* ---- layout: first section RVA 0x1000, raw data 0x200-aligned ---- */
    if (PE_HEADERS < (u32)(0x40 + 4 + 20 + 0xF0 + 40u * nsec)) {
        if (err_msg) *err_msg = "PE header overflow";
        return 1;
    }
    for (i = 0; i < SEC_COUNT; i++)
        if (cg->sec[i].used > 0xFFFFFFFFull - PE_SEC_ALIGN) {
            if (err_msg) *err_msg = "section too large";
            return 1;
        }
    rva[SEC_TEXT] = PE_SEC_ALIGN;
    end_rva = rva[SEC_TEXT] + (u32)cg->sec[SEC_TEXT].used;
    rva[SEC_RODATA] = pe_align(end_rva, PE_SEC_ALIGN);
    end_rva = rva[SEC_RODATA] + (u32)cg->sec[SEC_RODATA].used;
    rva[SEC_DATA] = pe_align(end_rva, PE_SEC_ALIGN);
    end_rva = rva[SEC_DATA] + (u32)cg->sec[SEC_DATA].used;
    rva[SEC_COUNT] = pe_align(end_rva, PE_SEC_ALIGN);       /* .reloc */
    end_rva = rva[SEC_COUNT] + reloc_size;
    sizeof_image = pe_align(end_rva, PE_SEC_ALIGN);
    cursor = PE_HEADERS;
    for (i = 0; i < SEC_COUNT; i++) {
        raw[i] = cursor;
        rawsz[i] = pe_align((u32)cg->sec[i].used, PE_FILE_ALIGN);
        cursor += rawsz[i];
    }
    raw[SEC_COUNT] = cursor;
    rawsz[SEC_COUNT] = 0;                    /* backpatched after reloc_build */

    if ((u64)cursor > PE_IMAGE_BYTES) {
        if (err_msg) *err_msg = "image too large";
        return 1;
    }

    /* ---- section contents (image zeroed first, no .bss anywhere) ----
       the volatile pointer keeps the loop a plain byte loop (no memset
       call: the compiler sources call no C library, architecture.md §2) */
    {
        u8 *volatile zp = img;
        u32 n = cursor;
        while (n--) *zp++ = 0;
    }
    for (i = 0; i < SEC_COUNT; i++) {
        u32 j;
        for (j = 0; j < (u32)cg->sec[i].used; j++)
            img[raw[i] + j] = cg->sec[i].base[j];
    }

    /* ---- the one fixup patch pass (backend.md §3.3) ---- */
    nsites = 0;   /* nabs above only decided whether .reloc exists */
    for (i = 0; i < cg->nfixups; i++) {
        Fixup *f = &cg->fixups[i];
        u32 site_rva, target_rva;
        u64 value;
        u8 *at;
        if (!cg->labels[f->label].defined) {
            if (err_msg) *err_msg = "undefined label at patch time";
            return 1;
        }
        site_rva = rva[f->sec] + f->off;
        target_rva = rva[cg->labels[f->label].sec] + cg->labels[f->label].off;
        at = img + raw[f->sec] + f->off;
        if (f->kind == FX_ABS64) {
            pe_site_mem[nsites++] = site_rva;   /* nsites <= nabs <= cap */
            w64(at, (u64)PE_IMAGE_BASE + target_rva + f->addend);
        } else if (f->kind == FX_REL32_RIP) {
            value = (u64)target_rva + f->addend - ((u64)site_rva + 4);
            w32(at, (u32)value);
        } else {
            value = (u64)target_rva - ((u64)site_rva + 4);
            w32(at, (u32)value);
        }
    }

    /* ---- base relocations for the ABS64 slots ---- */
    if (has_reloc) {
        sites_sort(pe_site_mem, nsites);
        if (reloc_build(img + raw[SEC_COUNT], PE_IMAGE_BYTES - raw[SEC_COUNT],
                        pe_site_mem, nsites, &reloc_size)) {
            if (err_msg) *err_msg = "relocation table too large";
            return 1;
        }
        rawsz[SEC_COUNT] = pe_align(reloc_size, PE_FILE_ALIGN);
        cursor = raw[SEC_COUNT] + rawsz[SEC_COUNT];
        end_rva = rva[SEC_COUNT] + reloc_size;
        sizeof_image = pe_align(end_rva, PE_SEC_ALIGN);
    }

    /* ---- headers, all multi-byte fields little-endian (§6.1) ---- */
    /* DOS header, 64 bytes */
    img[0] = 'M'; img[1] = 'Z';
    w32(img + 0x3C, 0x40);
    /* PE signature */
    img[0x40] = 'P'; img[0x41] = 'E'; img[0x42] = 0; img[0x43] = 0;
    /* COFF file header, 20 bytes */
    w16(img + 0x44, 0x8664);              /* IMAGE_FILE_MACHINE_X64 */
    w16(img + 0x46, (u16)nsec);           /* NumberOfSections */
    w32(img + 0x48, 0);                   /* TimeDateStamp */
    w32(img + 0x4C, 0);                   /* PointerToSymbolTable */
    w32(img + 0x50, 0);                   /* NumberOfSymbols */
    w16(img + 0x54, 0xF0);                /* SizeOfOptionalHeader */
    w16(img + 0x56, 0x0022);              /* EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE */
    /* optional header, PE32+ (112 bytes) + 16 data directories */
    {
        u8 *o = img + 0x58;
        u32 init = rawsz[SEC_RODATA] + rawsz[SEC_DATA] +
                   (has_reloc ? rawsz[SEC_COUNT] : 0);
        w16(o + 0, 0x20B);                /* PE32+ Magic */
        o[2] = 0; o[3] = 0;               /* linker version */
        w32(o + 4, rawsz[SEC_TEXT]);      /* SizeOfCode */
        w32(o + 8, init);                 /* SizeOfInitializedData */
        w32(o + 12, 0);                   /* SizeOfUninitializedData: no .bss */
        w32(o + 16, rva[SEC_TEXT] + cg->labels[0].off);   /* AddressOfEntryPoint */
        w32(o + 20, rva[SEC_TEXT]);       /* BaseOfCode */
        w64(o + 24, PE_IMAGE_BASE);       /* ImageBase */
        w32(o + 32, PE_SEC_ALIGN);
        w32(o + 36, PE_FILE_ALIGN);
        w16(o + 40, 0); w16(o + 42, 0);   /* OS version */
        w16(o + 44, 0); w16(o + 46, 0);   /* image version */
        w16(o + 48, 0); w16(o + 50, 0);   /* subsystem version */
        w32(o + 52, 0);                   /* Win32VersionValue */
        w32(o + 56, sizeof_image);
        w32(o + 60, PE_HEADERS);          /* SizeOfHeaders */
        w32(o + 64, 0);                   /* CheckSum: loaders do not verify */
        w16(o + 68, 10);                  /* Subsystem: EFI_APPLICATION */
        w16(o + 70, 0);                   /* DllCharacteristics */
        w64(o + 72, 0x100000);            /* SizeOfStackReserve */
        w64(o + 80, 0x1000);              /* SizeOfStackCommit */
        w64(o + 88, 0);                   /* SizeOfHeapReserve */
        w64(o + 96, 0);                   /* SizeOfHeapCommit */
        w32(o + 104, 0);                  /* LoaderFlags */
        w32(o + 108, 16);                 /* NumberOfRvaAndSizes */
        /* data directories: only 5 (BaseRelocationTable) is ever nonzero */
        if (has_reloc) {
            w32(o + 112 + 5 * 8, rva[SEC_COUNT]);
            w32(o + 112 + 5 * 8 + 4, reloc_size);
        }
    }
    /* section headers, 40 bytes each, in order */
    {
        static const char names[SEC_COUNT + 1][9] = {
            ".text\0\0\0", ".rdata\0\0", ".data\0\0\0", ".reloc\0\0"
        };
        static const u32 chars[SEC_COUNT + 1] = {
            0x60000020u, 0x40000040u, 0xC0000040u, 0x42000040u
        };
        u32 s;
        for (s = 0; s < nsec; s++) {
            u8 *h = img + 0x148 + 40 * s;
            u32 vsize = s < SEC_COUNT ? (u32)cg->sec[s].used : reloc_size;
            u32 j;
            for (j = 0; j < 8; j++) h[j] = (u8)names[s][j];
            w32(h + 8, vsize);                    /* VirtualSize */
            w32(h + 12, rva[s]);                  /* VirtualAddress */
            w32(h + 16, rawsz[s]);                /* SizeOfRawData */
            w32(h + 20, rawsz[s] ? raw[s] : 0);   /* PointerToRawData */
            w32(h + 24, 0);                       /* PointerToRelocations */
            w32(h + 28, 0);                       /* PointerToLinenumbers */
            w16(h + 32, 0);                       /* NumberOfRelocations */
            w16(h + 34, 0);                       /* NumberOfLinenumbers */
            w32(h + 36, chars[s]);                /* Characteristics */
        }
    }

    if (image) *image = img;
    if (size) *size = cursor;
    return 0;
}
