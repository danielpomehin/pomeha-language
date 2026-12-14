/* test_codegen: count_op, scan_zero_stores, test_min. */

#include "suite.h"

/* occurrences of pat whose preceding byte is none of excl[0..nexcl-1]:
   the narrower store/load encodings are byte-suffixes of the wider
   disp8-0 forms (89 41 00 sits inside 48 89 41 00 and 66 89 41 00), so
   the wider encodings must not count as narrow ones */
int count_op(const u8 *buf, u32 used, const u8 *pat, u32 plen,
                    const u8 *excl, u32 nexcl)
{
    u32 i, n = 0;
    for (i = 0; i + plen <= used; i++) {
        u32 k;
        int ok = 1;
        for (k = 0; k < plen; k++)
            if (buf[i + k] != pat[k]) { ok = 0; break; }
        if (!ok || (i > 0 && nexcl > 0)) {
            u32 j;
            for (j = 0; ok && j < nexcl; j++)
                if (i > 0 && buf[i - 1] == excl[j]) ok = 0;
        }
        if (ok) n++;
    }
    return (int)n;
}

/* immediate-to-memory zero stores: mov r/m, imm with all-zero immediates,
   counted by width class z[0..3] = 8/4/2/1-byte stores (48 C7 / C7 /
   66 C7 / C6, reg field 0, memory operand). The union zeroing pass
   (codegen.h union block) is the only source of such stores in the
   union test programs: member values travel through registers, globals
   fold into section images, pure literals load via registers. */
void scan_zero_stores(const u8 *t, u32 used, u32 z[4])
{
    u32 i = 0;
    z[0] = z[1] = z[2] = z[3] = 0;
    while (i < used) {
        u32 moff = 0, wcls = 4;
        if (t[i] == 0x48 && i + 2 < used && t[i + 1] == 0xC7) { moff = 2; wcls = 0; }
        else if (t[i] == 0xC7) { moff = 1; wcls = 1; }
        else if (t[i] == 0x66 && i + 2 < used && t[i + 1] == 0xC7) { moff = 2; wcls = 2; }
        else if (t[i] == 0xC6) { moff = 1; wcls = 3; }
        if (wcls == 4) { i++; continue; }
        {
            u32 m = t[i + moff], mod = (m >> 6) & 3, immlen, pos;
            if (((m >> 3) & 7) != 0 || mod == 3 ||
                (mod == 0 && (m & 7) == 5)) { i++; continue; }  /* /0, memory, not RIP-rel */
            immlen = (wcls <= 1) ? 4 : (wcls == 2 ? 2 : 1);
            pos = i + moff + 1;
            if ((m & 7) == 4) pos++;            /* SIB byte follows */
            if (mod == 1) pos += 1;             /* disp8 */
            else if (mod == 2) pos += 4;        /* disp32 */
            if (pos + immlen > used) break;
            {
                u32 k, zero = 1;
                for (k = 0; k < immlen; k++)
                    if (t[pos + k] != 0) { zero = 0; break; }
                if (zero) z[wcls]++;
            }
            i = pos + immlen;                   /* skip the whole store */
        }
    }
}

void test_min(void)
{
    Codegen cg;
    const Program *p;
    Decl *dn;
    Block *b;
    Stmt *r;
    Type *ti32;
    Expr *e42;
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;

    reset_pool();
    t_src = (const u8 *)MIN_SRC;
    ti32 = test_codegen_ty_prim(PR_I32);
    e42 = e_int(42);
    r = st_ret(e42);
    b = blk(&r, 1);
    dn = d_fn("fn main", 3, 4, ti32, NULL, 0, b);
    p = prog(&dn, 1);

    codegen_init(&cg, p, &target_uefi, t_src);
    ck(codegen_run(&cg) == 0, "min: codegen succeeds");
    if (cg.err) return;
    ck(cg.nlabels == 2, "min: two labels (_Start, main)");
    ck(cg.labels[0].defined == 1 && cg.labels[0].sec == SEC_TEXT &&
       cg.labels[0].off == 0, "min: _Start at text offset 0");
    ck(cg.labels[1].defined == 1 && cg.labels[1].off == 14,
       "min: main at text offset 14");
    ck(cg.nfixups == 1, "min: one fixup (call main in the stub)");
    ck(cg.fixups[0].kind == FX_REL32_BR && cg.fixups[0].label == 1 &&
       cg.fixups[0].off == 5, "min: fixup site is the call rel32 operand");

    text = cg.sec[SEC_TEXT].base;
    /* entry stub: sub rsp,40; call main; add rsp,40; ret */
    ck(byte_at(text, 0, 0x48) && byte_at(text, 1, 0x83) && byte_at(text, 2, 0xEC) &&
       byte_at(text, 3, 0x28), "min: stub sub rsp,40 = 48 83 EC 28");
    ck(byte_at(text, 4, 0xE8), "min: stub call rel32 = E8");
    ck(byte_at(text, 9, 0x48) && byte_at(text, 10, 0x83) && byte_at(text, 11, 0xC4) &&
       byte_at(text, 12, 0x28), "min: stub add rsp,40 = 48 83 C4 28");
    ck(byte_at(text, 13, 0xC3), "min: stub ret = C3");
    /* main: prologue sub rsp,8; mov eax,42; add rsp,8; ret; dead guard */
    ck(byte_at(text, 14, 0x48) && byte_at(text, 15, 0x83) && byte_at(text, 16, 0xEC) &&
       byte_at(text, 17, 0x08), "min: main prologue sub rsp,8 = 48 83 EC 08");
    ck(byte_at(text, 18, 0xB8) && byte_at(text, 19, 0x2A) && byte_at(text, 20, 0) &&
       byte_at(text, 21, 0) && byte_at(text, 22, 0), "min: mov eax,42 = B8 2A 00 00 00");
    ck(byte_at(text, 23, 0x48) && byte_at(text, 24, 0x83) && byte_at(text, 25, 0xC4) &&
       byte_at(text, 26, 0x08), "min: main epilogue add rsp,8 = 48 83 C4 08");
    ck(byte_at(text, 27, 0xC3), "min: main ret = C3");
    ck(byte_at(text, 28, 0x48) && byte_at(text, 29, 0x83) && byte_at(text, 30, 0xC4) &&
       byte_at(text, 31, 0x08) && byte_at(text, 32, 0xC3),
       "min: unreachable guard epilogue");
    ck(cg.sec[SEC_TEXT].used == 33, "min: .text is 33 bytes");
    ck(cg.sec[SEC_RODATA].used == 0 && cg.sec[SEC_DATA].used == 0,
       "min: no .rodata/.data");

    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "min: pe_write succeeds");
    if (msg) ck(0, msg);
    /* patched call: rel32 at image[0x205] must reach main at RVA 0x100E */
    ck(rd32(img + 0x205) == 0x100E - 0x1009, "min: patched rel32 = 5");
    check_fixups(&cg, img, "min");

    /* PE header layout (docs/backend.md §6.1) */
    ck(img[0] == 'M' && img[1] == 'Z', "min: DOS MZ");
    ck(rd32(img + 0x3C) == 0x40, "min: e_lfanew = 0x40");
    ck(img[0x40] == 'P' && img[0x41] == 'E' && img[0x42] == 0 && img[0x43] == 0,
       "min: PE signature");
    ck(rd16(img + 0x44) == 0x8664, "min: Machine = 0x8664");
    ck(rd16(img + 0x46) == 3, "min: NumberOfSections = 3 (no .reloc)");
    ck(rd32(img + 0x48) == 0 && rd32(img + 0x4C) == 0 && rd32(img + 0x50) == 0,
       "min: symbol table fields 0");
    ck(rd16(img + 0x54) == 0xF0, "min: SizeOfOptionalHeader = 0xF0");
    ck(rd16(img + 0x56) == 0x0022, "min: Characteristics = 0x0022");
    {
        const u8 *o = img + 0x58;
        ck(rd16(o + 0) == 0x20B, "min: optional Magic = 0x20B");
        ck(rd32(o + 4) == 0x200, "min: SizeOfCode = 0x200");
        ck(rd32(o + 8) == 0, "min: SizeOfInitializedData = 0");
        ck(rd32(o + 12) == 0, "min: SizeOfUninitializedData = 0 (no .bss)");
        ck(rd32(o + 16) == 0x1000, "min: AddressOfEntryPoint = 0x1000");
        ck(rd32(o + 20) == 0x1000, "min: BaseOfCode = .text RVA");
        ck(rd64(o + 24) == 0x10000000, "min: ImageBase = 0x10000000");
        ck(rd32(o + 32) == 0x1000 && rd32(o + 36) == 0x200,
           "min: Section/FileAlignment");
        ck(rd32(o + 52) == 0, "min: Win32VersionValue = 0");
        ck(rd32(o + 56) == 0x2000, "min: SizeOfImage = 0x2000");
        ck(rd32(o + 60) == 0x200, "min: SizeOfHeaders = 0x200");
        ck(rd32(o + 64) == 0, "min: CheckSum = 0");
        ck(rd16(o + 68) == 10, "min: Subsystem = 10 EFI_APPLICATION");
        ck(rd16(o + 70) == 0, "min: DllCharacteristics = 0");
        ck(rd64(o + 72) == 0x100000 && rd64(o + 80) == 0x1000,
           "min: stack reserve/commit");
        ck(rd64(o + 88) == 0 && rd64(o + 96) == 0, "min: heap fields 0");
        ck(rd32(o + 104) == 0 && rd32(o + 108) == 16,
           "min: LoaderFlags 0, NumberOfRvaAndSizes 16");
        {
            u32 d;
            for (d = 0; d < 16; d++)
                if (d != 5)
                    ck(rd32(o + 112 + d * 8) == 0 && rd32(o + 116 + d * 8) == 0,
                       "min: data directory zero");
        }
        ck(rd32(o + 112 + 5 * 8) == 0, "min: directory 5 empty without .reloc");
    }
    {
        const u8 *h = img + 0x148;
        ck(memcmp(h, ".text", 6) == 0, "min: .text name");
        ck(rd32(h + 8) == 33, "min: .text VirtualSize = 33");
        ck(rd32(h + 12) == 0x1000, "min: .text VirtualAddress");
        ck(rd32(h + 16) == 0x200, "min: .text SizeOfRawData");
        ck(rd32(h + 20) == 0x200, "min: .text PointerToRawData");
        ck(rd32(h + 36) == 0x60000020u, "min: .text Characteristics");
        ck(memcmp(h + 40, ".rdata", 7) == 0, "min: .rdata name");
        ck(rd32(h + 40 + 12) == 0x2000, "min: .rdata RVA follows .text page");
        ck(rd32(h + 40 + 16) == 0 && rd32(h + 40 + 20) == 0,
           "min: .rdata empty: raw size and pointer 0");
        ck(rd32(h + 40 + 36) == 0x40000040u, "min: .rdata Characteristics");
        ck(memcmp(h + 80, ".data", 6) == 0, "min: .data name");
        ck(rd32(h + 80 + 12) == 0x2000, "min: .data RVA");
        ck(rd32(h + 80 + 36) == 0xC0000040u, "min: .data Characteristics");
    }
    ck(imgsize == 0x400, "min: image ends after the last raw section");
    ck(img[0x400 - 1] == 0, "min: image zero-padded");
}
