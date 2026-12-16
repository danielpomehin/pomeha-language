/* test_pe.c — host unit tests for the PE32+ writer (own main, style of
   tests/test_elf.c, no test framework). The AST is built by hand (plain
   structs, static storage), so the tests link codegen.c + pe.c + elf.c and
   check what backend.md §6.1 defines: headers, section layout, the ABS64
   patch value, and the .reloc section (one DIR64 block per occupied 4-KB
   page, sites in ascending RVA order, data directory 5), plus an explicit
   error for everything §6.1 does not define. ABS64 fixups cannot occur
   naturally in v0.1 (no function or data pointers), so the tests append or
   rewrite fixups in a finished codegen run, as test_elf.c does. */

#include <stdio.h>
#include <string.h>

#include "../src/codegen.h"

static int g_fail = 0;

static void ck(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}

static u32 rd32(const u8 *p)
{
    return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

static u16 rd16(const u8 *p)
{
    return (u16)((u16)p[0] | (u16)p[1] << 8);
}

static u64 rd64(const u8 *p)
{
    return rd32(p) | (u64)rd32(p + 4) << 32;
}

/* ---- the smallest program, hand-built: fn main() -> i32 { return 42; } ---- */

static const char MIN_SRC[] = "fn main() -> i32 { return 42; }";

static Type  ty_i32;
static Expr  ex_lit;
static Stmt  st_ret;
static Block blk;
static Decl  decl_main;
static Program prog;

static void run_min(Codegen *cg)
{
    memset(&ty_i32, 0, sizeof ty_i32);
    ty_i32.kind = TY_PRIM;
    ty_i32.prim = PR_I32;
    memset(&ex_lit, 0, sizeof ex_lit);
    ex_lit.kind = EX_INT_LIT;
    ex_lit.u.int_val = 42;
    memset(&st_ret, 0, sizeof st_ret);
    st_ret.kind = ST_RETURN;
    st_ret.u.ret.value = &ex_lit;
    memset(&blk, 0, sizeof blk);
    blk.nstmts = 1;
    blk.stmts = &st_ret;
    memset(&decl_main, 0, sizeof decl_main);
    decl_main.kind = DE_FN;
    decl_main.u.fn.name.off = 3;
    decl_main.u.fn.name.len = 4;
    decl_main.u.fn.ret = &ty_i32;
    decl_main.u.fn.body = &blk;
    prog.decls = &decl_main;
    prog.ndecls = 1;

    codegen_init(cg, &prog, &target_uefi, (const u8 *)MIN_SRC);
    if (codegen_run(cg) != 0) {
        ck(0, "min: codegen succeeds");
        fprintf(stderr, "  min err: %s\n", cg->err_msg ? cg->err_msg : "?");
    }
}

/* ---- layout math mirrored from backend.md §6.1, independent of pe.c ---- */

#define T_BASE   0x10000000uLL
#define T_SECAL  0x1000u
#define T_FILEAL 0x200u
#define T_HDRS   0x200u

static u32 t_align(u32 v, u32 a) { return (v + a - 1) / a * a; }

static u32 t_rva(const Codegen *cg, int sec)   /* sec 0..2, 3 = .reloc */
{
    u32 rva = T_SECAL;
    int i;
    for (i = 0; i < sec; i++)
        rva = t_align(rva + (u32)cg->sec[i].used, T_SECAL);
    return rva;
}

static u32 t_raw(const Codegen *cg, int sec)
{
    u32 raw = T_HDRS;
    int i;
    for (i = 0; i < sec; i++)
        raw += t_align((u32)cg->sec[i].used, T_FILEAL);
    return raw;
}

static const u8 *shdr(const u8 *img, int s) { return img + 0x148 + 40 * s; }

/* ---- no ABS64: three sections, no .reloc, directory 5 is zero ---- */

static void test_plain(void)
{
    Codegen cg;
    u8 *img = NULL;
    u64 size = 0;
    const char *msg = NULL;

    run_min(&cg);
    if (cg.err) return;
    ck(pe_write(&cg, &img, &size, &msg) == 0, "plain: pe_write succeeds");
    ck(img[0] == 'M' && img[1] == 'Z' && rd32(img + 0x3C) == 0x40, "plain: DOS header");
    ck(memcmp(img + 0x40, "PE\0\0", 4) == 0, "plain: PE signature");
    ck(rd16(img + 0x44) == 0x8664, "plain: machine x64");
    ck(rd16(img + 0x46) == 3, "plain: three sections");
    ck(rd16(img + 0x54) == 0xF0 && rd16(img + 0x56) == 0x0022, "plain: optional header size, characteristics");
    ck(rd16(img + 0x58) == 0x20B, "plain: PE32+ magic");
    ck(rd32(img + 0x58 + 16) == t_rva(&cg, 0) + cg.labels[0].off, "plain: entry point = _Start");
    ck(rd64(img + 0x58 + 24) == T_BASE, "plain: image base");
    ck(rd16(img + 0x58 + 68) == 10, "plain: subsystem EFI application");
    ck(rd32(img + 0x58 + 112 + 5 * 8) == 0 && rd32(img + 0x58 + 112 + 5 * 8 + 4) == 0,
       "plain: data directory 5 is empty");
    ck(memcmp(shdr(img, 0), ".text", 6) == 0 && rd32(shdr(img, 0) + 12) == t_rva(&cg, 0),
       "plain: .text header");
    ck(size == t_raw(&cg, 3), "plain: image size ends after .data");
    ck(rd32(img + 0x58 + 56) == t_align(t_rva(&cg, 2) + (u32)cg.sec[SEC_DATA].used, T_SECAL),
       "plain: SizeOfImage without .reloc");
}

/* ---- one ABS64 site ---- */

static void test_abs64_one(void)
{
    Codegen cg;
    u8 *img = NULL;
    u64 size = 0;
    const char *msg = NULL;
    u32 site_rva, target_rva, rr, rw;
    const u8 *h, *blkp;

    run_min(&cg);
    if (cg.err) return;
    cg.fixups[0].kind = FX_ABS64;
    cg.fixups[0].addend = 16;
    ck(pe_write(&cg, &img, &size, &msg) == 0, "abs64: pe_write succeeds");
    if (msg) ck(0, msg);
    ck(rd16(img + 0x46) == 4, "abs64: four sections");
    site_rva = t_rva(&cg, cg.fixups[0].sec) + cg.fixups[0].off;
    target_rva = t_rva(&cg, cg.labels[cg.fixups[0].label].sec) + cg.labels[cg.fixups[0].label].off;
    ck(rd64(img + t_raw(&cg, cg.fixups[0].sec) + cg.fixups[0].off) == T_BASE + target_rva + 16,
       "abs64: patch value = ImageBase + target RVA + addend");
    rr = t_rva(&cg, 3);
    rw = t_raw(&cg, 3);
    ck(rd32(img + 0x58 + 112 + 5 * 8) == rr, "abs64: directory 5 RVA = .reloc RVA");
    ck(rd32(img + 0x58 + 112 + 5 * 8 + 4) == 12, "abs64: directory 5 size = 12");
    h = shdr(img, 3);
    ck(memcmp(h, ".reloc", 7) == 0, "abs64: .reloc name");
    ck(rd32(h + 8) == 12 && rd32(h + 12) == rr, "abs64: .reloc virtual size and RVA");
    ck(rd32(h + 16) == T_FILEAL && rd32(h + 20) == rw, "abs64: .reloc raw size and offset");
    ck(rd32(h + 36) == 0x42000040u, "abs64: .reloc characteristics");
    blkp = img + rw;
    ck(rd32(blkp) == (site_rva & ~0xFFFu), "abs64: block page RVA");
    ck(rd32(blkp + 4) == 12, "abs64: block size includes header and padding");
    ck(rd16(blkp + 8) == (u16)(0xA000u | (site_rva & 0xFFFu)), "abs64: DIR64 entry");
    ck(rd16(blkp + 10) == 0, "abs64: padding entry is type 0");
    ck(size == rw + T_FILEAL, "abs64: image size ends after .reloc");
    ck(rd32(img + 0x58 + 56) == t_align(rr + 12, T_SECAL), "abs64: SizeOfImage covers .reloc");
}

/* ---- several sites, unsorted, over two pages; repeated writes ---- */

static void add_site(Codegen *cg, u32 off, u64 addend)
{
    Fixup *f = &cg->fixups[cg->nfixups++];
    f->sec = SEC_DATA;
    f->kind = FX_ABS64;
    f->pad = 0;
    f->off = off;
    f->label = 1;
    f->addend = addend;
}

static void test_abs64_many(void)
{
    Codegen cg;
    u8 *img = NULL;
    u64 size = 0;
    const char *msg = NULL;
    u32 dr, rr, rw, i;
    const u8 *b;
    u32 want[3];

    run_min(&cg);
    if (cg.err) return;
    cg.sec[SEC_DATA].used = 0x1800;   /* zeroed buffer, spans two pages */
    add_site(&cg, 0x10, 1);
    add_site(&cg, 0x1008, 2);         /* deliberately out of order */
    add_site(&cg, 0x08, 3);
    ck(pe_write(&cg, &img, &size, &msg) == 0, "many: pe_write succeeds");
    if (msg) ck(0, msg);
    dr = t_rva(&cg, 2);               /* .data RVA */
    rr = t_rva(&cg, 3);
    rw = t_raw(&cg, 3);
    ck(rd32(img + 0x58 + 112 + 5 * 8) == rr && rd32(img + 0x58 + 112 + 5 * 8 + 4) == 24,
       "many: directory 5 covers exactly two 12-byte blocks");
    b = img + rw;
    want[0] = dr + 0x08; want[1] = dr + 0x10; want[2] = dr + 0x1008;
    ck(rd32(b) == (want[0] & ~0xFFFu) && rd32(b + 4) == 12, "many: first block header (two entries)");
    ck(rd16(b + 8) == (u16)(0xA000u | (want[0] & 0xFFF)), "many: entries ascending, first");
    ck(rd16(b + 10) == (u16)(0xA000u | (want[1] & 0xFFF)), "many: entries ascending, second");
    ck(rd32(b + 12) == (want[2] & ~0xFFFu) && rd32(b + 16) == 12, "many: second block header");
    ck(rd16(b + 20) == (u16)(0xA000u | (want[2] & 0xFFF)) && rd16(b + 22) == 0,
       "many: third entry and 4-byte padding");
    for (i = 0; i < 3; i++) {
        u32 off = i == 0 ? 0x10 : i == 1 ? 0x1008 : 0x08;
        ck(rd64(img + t_raw(&cg, 2) + off) ==
               T_BASE + t_rva(&cg, 0) + cg.labels[1].off + (i + 1),
           "many: every site patched with its own addend");
    }

    /* a second write over fewer sites must not see stale entries of the first */
    run_min(&cg);
    if (cg.err) return;
    cg.sec[SEC_DATA].used = 0x20;
    add_site(&cg, 0x18, 9);
    ck(pe_write(&cg, &img, &size, &msg) == 0, "again: pe_write succeeds");
    ck(rd32(img + 0x58 + 112 + 5 * 8 + 4) == 12, "again: .reloc holds exactly the live site");
    b = img + t_raw(&cg, 3);
    ck(rd32(b) == (t_rva(&cg, 2) & ~0xFFFu) && rd32(b + 4) == 12 &&
       rd16(b + 8) == (u16)(0xA000u | ((t_rva(&cg, 2) + 0x18) & 0xFFF)),
       "again: no stale or zero entries");
}

/* ---- errors: anything §6.1 does not define fails explicitly ---- */

static void expect_err(Codegen *cg, const char *want, const char *tag)
{
    u8 *img = NULL;
    u64 size = 0;
    const char *msg = NULL;
    char name[96];
    sprintf(name, "%s: pe_write fails", tag);
    ck(pe_write(cg, &img, &size, &msg) == 1, name);
    sprintf(name, "%s: message is \"%s\"", tag, want);
    ck(msg && strcmp(msg, want) == 0, name);
}

static void test_errors(void)
{
    Codegen cg;

    run_min(&cg);
    if (!cg.err) {
        cg.err = 1;
        expect_err(&cg, "codegen failed", "cgerr");
    }
    run_min(&cg);
    if (!cg.err) {
        cg.labels[1].defined = 0;
        expect_err(&cg, "undefined label at patch time", "undef");
    }
    run_min(&cg);
    if (!cg.err) {
        cg.sec[SEC_TEXT].used = 0xFFFFF000;
        expect_err(&cg, "section too large", "bigsec");
    }
    run_min(&cg);
    if (!cg.err) {
        cg.sec[SEC_TEXT].used = 0x8000000;   /* 128 MiB > the 64 MiB image block */
        expect_err(&cg, "image too large", "bigimg");
    }
}

int main(void)
{
    test_plain();
    test_abs64_one();
    test_abs64_many();
    test_errors();
    return g_fail ? 1 : 0;
}
