/* test_elf.c — host unit tests for the ELF64 SysV writer (own main, style
   of tests/test_codegen.c, no test framework). The AST is built by hand
   from the node layouts of parser.h (plain structs, static storage), so
   the tests link codegen.c + elf.c + pe.c and check exactly what
   backend.md §7 defines: ELF and program header fields, section layout
   and offsets, fixup resolution values, and an explicit error on anything
   section 7 does not define. Assertions about emitted .text bytes or
   label offsets stay relative to the actual codegen output (those bytes
   are codegen.c's contract, tested by tests/test_codegen.c); the ELF
   layout math here mirrors §7.1 independently of elf.c. */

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

/* ---- hand-built AST: static node pools and small builders ---- */

#define POOL 512
static Expr  exprs[POOL];  static u32 n_exprs;
static Stmt  stmts[POOL];  static u32 n_stmts;
static Block blocks[POOL]; static u32 n_blocks;
static Param params[POOL]; static u32 n_params;
static Decl  decls[POOL];  static u32 n_decls;
static Type  types[POOL];  static u32 n_types;

static const u8 *t_src;                 /* current program source */

static u32 soff(const char *pat, u32 rel)   /* name slice from the source */
{
    const char *p = strstr((const char *)t_src, pat);
    if (!p) return 0;
    return (u32)(p - (const char *)t_src) + rel;
}

static Slice sl(const char *pat, u32 rel, u32 len)
{
    Slice s;
    s.off = soff(pat, rel);
    s.len = len;
    return s;
}

static Type *ty_prim(int prim)
{
    Type *t = &types[n_types++];
    memset(t, 0, sizeof *t);
    t->kind = TY_PRIM;
    t->prim = (u8)prim;
    return t;
}

static Type *ty_ptr(Type *inner)
{
    Type *t = &types[n_types++];
    memset(t, 0, sizeof *t);
    t->kind = TY_PTR;
    t->u.inner = inner;
    return t;
}

static Type *ty_array(u64 len, Type *elem)
{
    Type *t = &types[n_types++];
    memset(t, 0, sizeof *t);
    t->kind = TY_ARRAY;
    t->u.arr.len = len;
    t->u.arr.elem = elem;
    return t;
}

static Expr *ex(int kind)
{
    Expr *e = &exprs[n_exprs++];
    memset(e, 0, sizeof *e);
    e->kind = (u8)kind;
    return e;
}

static Expr *e_int(u64 v)
{
    Expr *e = ex(EX_INT_LIT);
    e->u.int_val = v;
    return e;
}

static Expr *e_ident(const char *pat, u32 rel, u32 len)
{
    Expr *e = ex(EX_IDENT);
    e->u.name = sl(pat, rel, len);
    return e;
}

static Expr *e_bin(int op, Expr *l, Expr *r)
{
    Expr *e = ex(EX_BINARY);
    e->op = (u8)op;
    e->u.bin.lhs = l;
    e->u.bin.rhs = r;
    return e;
}

static Expr *e_un(int op, Expr *x)
{
    Expr *e = ex(EX_UNARY);
    e->op = (u8)op;
    e->u.un.operand = x;
    return e;
}

static Expr *e_call(const char *pat, u32 rel, u32 len, Expr **args, u32 n)
{
    Expr *e = ex(EX_CALL);
    u32 i;
    e->u.call.callee = ex(EX_IDENT);
    e->u.call.callee->u.name = sl(pat, rel, len);
    e->u.call.nargs = n;
    if (n) {
        for (i = 0; i < n; i++) exprs[n_exprs++] = *args[i];
        e->u.call.args = &exprs[n_exprs - n];
    } else {
        e->u.call.args = NULL;
    }
    return e;
}

static Expr *e_index(Expr *b, Expr *i)
{
    Expr *e = ex(EX_INDEX);
    e->u.idx.base = b;
    e->u.idx.index = i;
    return e;
}

static Expr *e_array(Expr **elems, u32 n)
{
    Expr *e = ex(EX_ARRAY_LIT);
    u32 i;
    e->u.arr.nelems = n;
    if (n) {
        for (i = 0; i < n; i++) exprs[n_exprs++] = *elems[i];
        e->u.arr.elems = &exprs[n_exprs - n];
    } else {
        e->u.arr.elems = NULL;
    }
    return e;
}

static Stmt *st(int kind)
{
    Stmt *s = &stmts[n_stmts++];
    memset(s, 0, sizeof *s);
    s->kind = (u8)kind;
    return s;
}

static Stmt *st_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init, int mut)
{
    Stmt *s = st(ST_LET);
    s->mut = (u8)mut;
    s->u.let.name = sl(pat, rel, len);
    s->u.let.ty = t;
    s->u.let.init = init;
    return s;
}

static Stmt *st_assign(Expr *target, Expr *value)
{
    Stmt *s = st(ST_ASSIGN);
    s->u.assign.target = target;
    s->u.assign.value = value;
    return s;
}

static Stmt *st_if(Expr *c, Block *thenb, Block *elseb)
{
    Stmt *s = st(ST_IF);
    s->u.ifsel.cond = c;
    s->u.ifsel.then_blk = thenb;
    s->u.ifsel.else_blk = elseb;
    return s;
}

static Stmt *st_ret(Expr *v)
{
    Stmt *s = st(ST_RETURN);
    s->u.ret.value = v;
    return s;
}

static Block *blk(Stmt **list, u32 n)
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

static Decl *d_fn(const char *pat, u32 rel, u32 len, Type *ret,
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

static Decl *d_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init, int mut)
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

static const Program *prog(Decl **list, u32 n)
{
    static Program p;
    static Decl pd[POOL];
    u32 i;
    for (i = 0; i < n; i++) pd[i] = *list[i];
    p.decls = n ? pd : NULL;
    p.ndecls = n;
    return &p;
}

static void reset_pool(void)
{
    n_exprs = n_stmts = n_blocks = n_params = n_decls = n_types = 0;
}

/* ---- ELF layout math mirrored from backend.md §7.1, independent of
   elf.c: the header page is 0x1000, .text starts there, .rodata follows
   contiguously inside the R+X segment, .data starts at the next 0x1000
   boundary, every vaddr = 0x400000 + file offset ---- */

#define T_BASE       0x400000uLL
#define T_SEG_ALIGN  0x1000uLL

static u64 t_va_of(Codegen *cg, SecId s)
{
    u64 off = T_SEG_ALIGN;               /* .text after the header page */
    SecId i;
    for (i = SEC_TEXT; i < s; i++)
        off += cg->sec[i].used;          /* .rodata is contiguous in R+X */
    if (s == SEC_DATA)
        off = (off + (T_SEG_ALIGN - 1)) & ~(T_SEG_ALIGN - 1);
    return T_BASE + off;
}

static u64 t_doff(Codegen *cg)           /* file offset of the R+W segment */
{
    return t_va_of(cg, SEC_DATA) - T_BASE;
}

static void check_fixups(Codegen *cg, const u8 *img, const char *tag)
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

/* run one MIN program through codegen with the Linux target; returns the
   program source through *src_out for slice offsets */
static const char MIN_SRC[] = "fn main() -> i32 { return 42; }";

static void run_min(Codegen *cg)
{
    const Program *p;
    Decl *dn;
    Block *b;
    Stmt *r;
    Type *ti32;

    reset_pool();
    t_src = (const u8 *)MIN_SRC;
    ti32 = ty_prim(PR_I32);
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

static void test_min(void)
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

/* ---- GLB: calls, globals, if — exercises .rodata/.data layout and
   cross-section RIP fixups ---- */

static const char GLB_SRC[] =
    "fn add2(x: u64, y: u64) -> u64 {\n"
    "    return x + y;\n"
    "}\n"
    "fn main() -> i32 {\n"
    "    COUNT = add2(2, 40);\n"
    "    let q: *u8 = &TBL;\n"
    "    (*q)[1] = 9;\n"
    "    if COUNT != 43 {\n"
    "        return 1;\n"
    "    }\n"
    "    return 0;\n"
    "}\n"
    "let COUNT: u64 = 7;\n"
    "let TBL: [4]u8 = [1, 2, 3, 4];\n";

static void test_globals(void)
{
    Codegen cg;
    const Program *p;
    Type *tu64 = NULL, *tu8 = NULL, *ti32 = NULL, *ttbl = NULL, *tpu8 = NULL;
    Decl *list[4];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *ph;
    u32 i, nbr = 0, nrip = 0, nabs = 0;
    u64 ro_off, data_off;

    reset_pool();
    t_src = (const u8 *)GLB_SRC;
    tu64 = ty_prim(PR_U64);
    tu8 = ty_prim(PR_U8);
    ti32 = ty_prim(PR_I32);
    ttbl = ty_array(4, tu8);
    tpu8 = ty_ptr(ttbl);

    /* fn add2(x: u64, y: u64) -> u64 { return x + y; } */
    {
        Param *pl = &params[n_params];
        params[n_params++] = (Param){ sl("(x:", 1, 1), tu64 };
        params[n_params++] = (Param){ sl(", y:", 2, 1), tu64 };
        Stmt *r = st_ret(e_bin(B_ADD, e_ident("(x:", 1, 1),
                                      e_ident(", y:", 2, 1)));
        list[0] = d_fn("fn add2", 3, 4, tu64, pl, 2, blk(&r, 1));
    }
    /* fn main() -> i32 { ... } (same body shape as test_codegen rich) */
    {
        Expr *a0 = e_int(2), *a1 = e_int(40);
        Expr *args[2];
        args[0] = a0; args[1] = a1;
        Stmt *s0 = st_assign(e_ident("COUNT", 0, 5),
                             e_call("add2(", 0, 4, args, 2));
        Stmt *s1 = st_let("let q", 4, 1, tpu8,
                          e_un(U_ADDR, e_ident("&TBL", 1, 3)), 0);
        Stmt *s2 = st_assign(e_index(e_un(U_DEREF, e_ident("q", 0, 1)),
                                     e_int(1)), e_int(9));
        Stmt *s3 = st_if(e_bin(B_NE, e_ident("COUNT", 0, 5), e_int(43)),
                         blk(NULL, 0), NULL);
        {
            Stmt *r1 = st_ret(e_int(1));
            s3->u.ifsel.then_blk = blk(&r1, 1);
        }
        Stmt *r0 = st_ret(e_int(0));
        Stmt *lst[5];
        lst[0] = s0; lst[1] = s1; lst[2] = s2; lst[3] = s3; lst[4] = r0;
        list[1] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 5));
    }
    /* globals after the functions: COUNT then TBL (source order) */
    list[2] = d_let("COUNT", 0, 5, tu64, e_int(7), 1);
    {
        Expr *e1 = e_int(1), *e2 = e_int(2), *e3 = e_int(3), *e4 = e_int(4);
        Expr *els[4];
        els[0] = e1; els[1] = e2; els[2] = e3; els[3] = e4;
        list[3] = d_let("TBL", 0, 3, ttbl, e_array(els, 4), 0);
    }
    p = prog(list, 4);

    codegen_init(&cg, p, &target_linux, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "glb: codegen succeeds");
        fprintf(stderr, "  glb err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    ck(cg.nlabels == 7, "glb: 7 labels (start, 2 fns, 2 globals, 2 branch)");
    ck(cg.nfixups == 6, "glb: 6 fixups (2 calls, 3 RIP globals, 1 branch)");
    ck(cg.fixups[0].kind == FX_REL32_BR && cg.fixups[0].label == 2,
       "glb: stub calls main");
    for (i = 0; i < cg.nfixups; i++) {
        if (cg.fixups[i].kind == FX_REL32_BR) nbr++;
        else if (cg.fixups[i].kind == FX_REL32_RIP) nrip++;
        else nabs++;
    }
    ck(nbr == 3 && nrip == 3 && nabs == 0,
       "glb: no ABS64 in v0.1, kinds split 3 BR / 3 RIP");
    ck(cg.sec[SEC_DATA].used == 8 && cg.sec[SEC_DATA].base[0] == 7,
       "glb: .data holds COUNT = 7");
    ck(cg.sec[SEC_RODATA].used == 4 && cg.sec[SEC_RODATA].base[0] == 1 &&
       cg.sec[SEC_RODATA].base[1] == 2 && cg.sec[SEC_RODATA].base[2] == 3 &&
       cg.sec[SEC_RODATA].base[3] == 4, "glb: .rodata holds TBL = 1 2 3 4");

    ck(elf_write(&cg, &img, &imgsize, &msg) == 0, "glb: elf_write succeeds");
    if (msg) ck(0, msg);

    /* phdr1 now covers header page + .text + .rodata contiguously */
    ph = img + 64;
    ck(rd64(ph + 32) == T_SEG_ALIGN + cg.sec[SEC_TEXT].used +
       cg.sec[SEC_RODATA].used, "glb: ph1 filesz covers .text + .rodata");
    /* phdr2 covers .data exactly */
    ph += 56;
    ck(rd32(ph + 4) == 6, "glb: ph2 flags R+W");
    ck(rd64(ph + 8) == t_doff(&cg), "glb: ph2 offset at the next boundary");
    ck(rd64(ph + 16) == T_BASE + t_doff(&cg), "glb: ph2 vaddr follows");
    ck(rd64(ph + 32) == 8 && rd64(ph + 40) == 8, "glb: ph2 filesz/memsz = 8");
    ck(rd64(ph + 48) == T_SEG_ALIGN, "glb: ph2 align 0x1000");

    /* section bytes at the §7.1 offsets: TBL in R+X, COUNT in R+W */
    ro_off = t_va_of(&cg, SEC_RODATA) - T_BASE;
    data_off = t_doff(&cg);
    ck(img[ro_off] == 1 && img[ro_off + 1] == 2 && img[ro_off + 2] == 3 &&
       img[ro_off + 3] == 4, "glb: TBL image at its computed file offset");
    ck(img[data_off] == 7 && img[data_off + 1] == 0 && img[data_off + 7] == 0,
       "glb: COUNT image at its computed file offset");
    ck(img[data_off - 1] == 0, "glb: segment gap zeroed");

    check_fixups(&cg, img, "glb");
    ck(imgsize == t_doff(&cg) + cg.sec[SEC_DATA].used,
       "glb: image size = .data segment end");
}

/* ---- ABS64: on Linux it resolves statically to the fixed 0x400000 base
   (backend.md §3.3, §7.1) and produces no relocation table. v0.1 cannot
   produce an ABS64 fixup naturally (no function/data pointers), so the
   test rewrites the stub call fixup in place to exercise the patch value
   and the addend fold. ---- */

static void test_abs64(void)
{
    Codegen cg;
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    u64 site_va, target_va;
    const u8 *site;

    run_min(&cg);
    if (cg.err) return;
    cg.fixups[0].kind = FX_ABS64;
    cg.fixups[0].addend = 16;
    ck(elf_write(&cg, &img, &imgsize, &msg) == 0, "abs64: elf_write succeeds");
    if (msg) ck(0, msg);
    site_va = t_va_of(&cg, (SecId)cg.fixups[0].sec) + cg.fixups[0].off;
    target_va = t_va_of(&cg, (SecId)cg.labels[cg.fixups[0].label].sec) +
                cg.labels[cg.fixups[0].label].off;
    site = img + (site_va - T_BASE);
    ck(rd64(site) == target_va + 16,
       "abs64: static value = target vaddr + addend at the fixed base");
    ck(rd16(img + 56) == 3, "abs64: still exactly three phdrs");
    ck(rd64(img + 40) == 0, "abs64: e_shoff still 0, no tables added");
    ck(img[64 + 3 * 56] == 0, "abs64: no fourth program header");
}

/* ---- errors: anything section 7 does not define fails explicitly ---- */

static void expect_err(Codegen *cg, const char *want, const char *tag)
{
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    char name[96];
    sprintf(name, "%s: elf_write fails", tag);
    ck(elf_write(cg, &img, &imgsize, &msg) == 1, name);
    sprintf(name, "%s: message is \"%s\"", tag, want);
    ck(msg && strcmp(msg, want) == 0, name);
    ck(img == NULL, "err: no image returned");
}

static void test_errors(void)
{
    Codegen cg;

    /* a label the writer cannot resolve: §7 defines no symbols */
    run_min(&cg);
    if (!cg.err) {
        cg.labels[1].defined = 0;
        expect_err(&cg, "undefined label at patch time", "undef");
    }

    /* a section beyond the u32 offset space of the layout */
    run_min(&cg);
    if (!cg.err) {
        cg.sec[SEC_TEXT].used = 0xFFFFF000;
        expect_err(&cg, "section too large", "bigsec");
    }

    /* a section beyond the writer's static image block */
    run_min(&cg);
    if (!cg.err) {
        cg.sec[SEC_TEXT].used = 0x8000000;         /* 128 MiB > 64 MiB */
        expect_err(&cg, "image too large", "bigimg");
    }

    /* codegen already failed: the writer refuses the input */
    run_min(&cg);
    if (!cg.err) {
        cg.err = 1;
        expect_err(&cg, "codegen failed", "cgerr");
    }
}

int main(void)
{
    test_min();
    test_globals();
    test_abs64();
    test_errors();
    return g_fail ? 1 : 0;
}
