/* test_elf: blk, d_fn, d_let, prog, reset_pool, t_va_of, t_doff, check_fixups, run_min, test_min. */

#include "suite.h"

Block *blk(Stmt **list, u32 n)
{
    Block *b = &blocks[n_blocks++];
    u32 i;
    b->nstmts = n;
    if (n) {
        for (i = 0; i < n; i++) stmts[n_stmts++] = *list[i];
        b->stmts = &stmts[n_stmts - n];
    } else {
        b->stmts = NULL;
    }
    return b;
}

Decl *d_fn(const char *pat, u32 rel, u32 len, Type *ret,
                  Param *plist, u32 np, Block *body)
{
    Decl *d = &decls[n_decls++];
    memset(d, 0, sizeof *d);
    d->kind = DE_FN;
    d->u.fn.name = sl(pat, rel, len);
    d->u.fn.ret = ret;
    d->u.fn.params = np ? plist : NULL;
    d->u.fn.nparams = np;
    d->u.fn.body = body;
    return d;
}

Decl *d_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init, int mut)
{
    Decl *d = &decls[n_decls++];
    memset(d, 0, sizeof *d);
    d->kind = DE_LET;
    d->mut = (u8)mut;
    d->u.let.name = sl(pat, rel, len);
    d->u.let.ty = t;
    d->u.let.init = init;
    return d;
}

const Program *prog(Decl **list, u32 n)
{
    static Program p;
    static Decl pd[POOL];
    u32 i;
    for (i = 0; i < n; i++) pd[i] = *list[i];
    p.decls = n ? pd : NULL;
    p.ndecls = n;
    return &p;
}

void reset_pool(void)
{
    n_exprs = n_stmts = n_blocks = n_params = n_decls = n_types = 0;
}

u64 t_va_of(Codegen *cg, SecId s)
{
    u64 off = T_SEG_ALIGN;               /* .text after the header page */
    SecId i;
    for (i = SEC_TEXT; i < s; i++)
        off += cg->sec[i].used;          /* .rodata is contiguous in R+X */
    if (s == SEC_DATA)
        off = (off + (T_SEG_ALIGN - 1)) & ~(T_SEG_ALIGN - 1);
    return T_BASE + off;
}

u64 t_doff(Codegen *cg)           /* file offset of the R+W segment */
{
    return t_va_of(cg, SEC_DATA) - T_BASE;
}

void check_fixups(Codegen *cg, const u8 *img, const char *tag)
{
    u32 i;
    for (i = 0; i < cg->nfixups; i++) {
        Fixup *f = &cg->fixups[i];
        char name[96];
        u64 site_va = t_va_of(cg, (SecId)f->sec) + f->off;
        u64 target_va = t_va_of(cg, (SecId)cg->labels[f->label].sec) +
                        cg->labels[f->label].off;
        const u8 *site = img + (site_va - T_BASE);
        sprintf(name, "%s: fixup %u label defined", tag, i);
        ck(cg->labels[f->label].defined == 1, name);
        if (f->kind == FX_REL32_BR || f->kind == FX_REL32_RIP) {
            u64 rel = (u64)(long long)(s32)rd32(site);   /* sign-extended */
            sprintf(name, "%s: fixup %u rel32 resolved (kind %u)", tag, i,
                    f->kind);
            ck(site_va + 4 + rel == target_va, name);
        } else {
            sprintf(name, "%s: fixup %u ABS64 value", tag, i);
            ck(rd64(site) == target_va + f->addend, name);
        }
    }
}

void run_min(Codegen *cg)
{
    const Program *p;
    Decl *dn;
    Block *b;
    Stmt *r;
    Type *ti32;

    reset_pool();
    t_src = (const u8 *)MIN_SRC;
    ti32 = test_elf_ty_prim(PR_I32);
    r = st_ret(e_int(42));
    b = blk(&r, 1);
    dn = d_fn("fn main", 3, 4, ti32, NULL, 0, b);
    p = prog(&dn, 1);

    codegen_init(cg, p, &target_linux, t_src);
    if (codegen_run(cg) != 0) {
        ck(0, "min: codegen succeeds");
        fprintf(stderr, "  min err: %s\n", cg->err_msg ? cg->err_msg : "?");
    }
}

/* ---- MIN: fn main() -> i32 { return 42; } ---- */
void test_min(void)
{
    Codegen cg;
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *ph;
    u32 i;

    run_min(&cg);
    if (cg.err) return;
    ck(cg.nlabels == 2, "min: two labels (_Start, main)");
    ck(cg.labels[0].defined == 1 && cg.labels[0].sec == SEC_TEXT &&
       cg.labels[0].off == 0, "min: _Start first in .text (backend.md §2)");
    ck(cg.labels[1].defined == 1 && cg.labels[1].sec == SEC_TEXT,
       "min: main defined in .text");
    ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
       cg.fixups[0].label == 1, "min: stub call fixup to main");
    ck(cg.sec[SEC_RODATA].used == 0 && cg.sec[SEC_DATA].used == 0,
       "min: no .rodata/.data");

    ck(elf_write(&cg, &img, &imgsize, &msg) == 0, "min: elf_write succeeds");
    if (msg) ck(0, msg);

    /* ELF header fields (docs/backend.md §7.1) */
    ck(img[0] == 0x7F && img[1] == 'E' && img[2] == 'L' && img[3] == 'F',
       "min: 0x7F ELF magic");
    ck(img[4] == 2, "min: EI_CLASS = ELFCLASS64");
    ck(img[5] == 1, "min: EI_DATA = LSB");
    ck(img[6] == 1, "min: EI_VERSION = 1");
    for (i = 7; i < 16; i++)
        if (img[i] != 0) break;
    ck(i == 16, "min: ident bytes 7-15 zero (nothing defined there)");
    ck(rd16(img + 16) == 2, "min: e_type = ET_EXEC");
    ck(rd16(img + 18) == 62, "min: e_machine = EM_X86_64");
    ck(rd32(img + 20) == 1, "min: e_version = 1");
    ck(rd64(img + 24) == T_BASE + T_SEG_ALIGN + cg.labels[0].off,
       "min: e_entry = _Start vaddr");
    ck(rd64(img + 32) == 64, "min: e_phoff = 64");
    ck(rd64(img + 40) == 0, "min: e_shoff = 0 (no section headers)");
    ck(rd32(img + 48) == 0, "min: e_flags = 0");
    ck(rd16(img + 52) == 64, "min: e_ehsize = 64");
    ck(rd16(img + 54) == 56, "min: e_phentsize = 56");
    ck(rd16(img + 56) == 3, "min: e_phnum = 3");
    ck(rd16(img + 58) == 0, "min: e_shentsize = 0");
    ck(rd16(img + 60) == 0, "min: e_shnum = 0");
    ck(rd16(img + 62) == 0, "min: e_shstrndx = 0");

    /* program header 1: PT_LOAD R+X over header page + .text + .rodata */
    ph = img + 64;
    ck(rd32(ph + 0) == 1, "min: ph1 p_type = PT_LOAD");
    ck(rd32(ph + 4) == 5, "min: ph1 p_flags = 5 (R+X)");
    ck(rd64(ph + 8) == 0, "min: ph1 p_offset = 0 (covers the header page)");
    ck(rd64(ph + 16) == T_BASE, "min: ph1 p_vaddr = 0x400000");
    ck(rd64(ph + 24) == T_BASE, "min: ph1 p_paddr = p_vaddr");
    ck(rd64(ph + 32) == T_SEG_ALIGN + cg.sec[SEC_TEXT].used,
       "min: ph1 p_filesz = header page + .text");
    ck(rd64(ph + 40) == rd64(ph + 32), "min: ph1 p_memsz = p_filesz (no .bss)");
    ck(rd64(ph + 48) == T_SEG_ALIGN, "min: ph1 p_align = 0x1000");

    /* program header 2: PT_LOAD R+W over .data (empty here) */
    ph += 56;
    ck(rd32(ph + 0) == 1, "min: ph2 p_type = PT_LOAD");
    ck(rd32(ph + 4) == 6, "min: ph2 p_flags = 6 (R+W)");
    ck(rd64(ph + 8) == t_doff(&cg), "min: ph2 p_offset at 0x1000 boundary");
    ck(rd64(ph + 16) == T_BASE + t_doff(&cg),
       "min: ph2 p_vaddr = 0x400000 + p_offset");
    ck(rd64(ph + 24) == rd64(ph + 16), "min: ph2 p_paddr = p_vaddr");
    ck(rd64(ph + 32) == 0 && rd64(ph + 40) == 0,
       "min: ph2 p_filesz = p_memsz = .data size");
    ck(rd64(ph + 48) == T_SEG_ALIGN, "min: ph2 p_align = 0x1000");

    /* program header 3: PT_GNU_STACK, everything but type/flags zero */
    ph += 56;
    ck(rd32(ph + 0) == 0x6474E551u, "min: ph3 p_type = PT_GNU_STACK");
    ck(rd32(ph + 4) == 6, "min: ph3 p_flags = 6");
    ck(rd64(ph + 8) == 0 && rd64(ph + 16) == 0 && rd64(ph + 24) == 0,
       "min: ph3 offset/vaddr/paddr 0");
    ck(rd64(ph + 32) == 0 && rd64(ph + 40) == 0 && rd64(ph + 48) == 0,
       "min: ph3 filesz/memsz/align 0");

    /* section layout: .text bytes at 0x1000, header-page gap zeroed */
    check_fixups(&cg, img, "min");
    ck(img[T_SEG_ALIGN] != 0 || cg.sec[SEC_TEXT].used == 0,
       "min: .text bytes live at file offset 0x1000");
    ck(img[64 + 3 * 56] == 0 && img[T_SEG_ALIGN - 1] == 0,
       "min: header-page padding zeroed");
    ck(imgsize == t_doff(&cg) + cg.sec[SEC_DATA].used,
       "min: image ends at the last segment byte");
    ck(img[imgsize - 1] == 0, "min: image zero-filled to its end");
}
