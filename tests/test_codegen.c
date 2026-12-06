/* test_codegen.c — host unit tests for stage 4 codegen and the PE32+
   writer (own main, style of tests/test_lexer.c, no test framework).
   The AST is built by hand from the node layouts of parser.h (plain
   structs, static storage), so the tests link codegen.c + pe.c only and
   check exactly what the backend consumes: emitted instruction bytes,
   PE32+ header and section layout, and that every fixup resolves. */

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

static int byte_at(const u8 *buf, u32 off, u8 v)
{
    return buf && buf[off] == v;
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
static Field fields[POOL]; static u32 n_fields;
static FieldInit finits[POOL]; static u32 n_finits;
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

static Type *ty_named(const char *pat, u32 rel, u32 len)
{
    Type *t = &types[n_types++];
    memset(t, 0, sizeof *t);
    t->kind = TY_NAMED;
    t->u.name = sl(pat, rel, len);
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

static Expr *e_cast(Type *t, Expr *x)
{
    Expr *e = ex(EX_CAST);
    e->u.cast.ty = t;
    e->u.cast.operand = x;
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

static FieldInit *finit(const char *pat, u32 rel, u32 len, Expr *val)
{
    FieldInit *f = &finits[n_finits++];
    f->name = sl(pat, rel, len);
    f->val = val;
    return f;
}

static Expr *e_struct(FieldInit **list, u32 n)
{
    Expr *e = ex(EX_STRUCT_LIT);
    u32 i;
    e->u.slit.ninits = n;
    if (n) {
        for (i = 0; i < n; i++) finits[n_finits++] = *list[i];
        e->u.slit.inits = &finits[n_finits - n];
    } else {
        e->u.slit.inits = NULL;
    }
    return e;
}

static Expr *e_field(Expr *base, const char *pat, u32 rel, u32 len)
{
    Expr *e = ex(EX_FIELD);
    e->u.fld.base = base;
    e->u.fld.name = sl(pat, rel, len);
    return e;
}

static Field *fld(const char *pat, u32 rel, u32 len, Type *t)
{
    Field *f = &fields[n_fields++];
    f->name = sl(pat, rel, len);
    f->ty = t;
    return f;
}

static Decl *d_struct(const char *pat, u32 rel, u32 len, Field *flist, u32 nf)
{
    Decl *d = &decls[n_decls++];
    memset(d, 0, sizeof *d);
    d->kind = DE_STRUCT;
    d->u.strct.name = sl(pat, rel, len);
    d->u.strct.fields = nf ? flist : NULL;
    d->u.strct.nfields = nf;
    return d;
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
    n_exprs = n_stmts = n_blocks = n_params = n_fields = n_finits = 0;
    n_decls = n_types = 0;
}

/* ---- common checks over one produced image ---- */

/* every REL32 fixup must point exactly at its label after the patch pass;
   the layout math mirrors backend.md §6.1 independently of pe.c */
static u32 t_rva_of(Codegen *cg, SecId s)
{
    u32 rva = 0x1000;
    SecId i;
    for (i = SEC_TEXT; i < s; i++) {
        rva += (u32)cg->sec[i].used;
        rva = (rva + 0xFFFu) & ~0xFFFu;
    }
    return rva;
}

static void check_fixups(Codegen *cg, const u8 *img, const char *tag)
{
    u32 i;
    for (i = 0; i < cg->nfixups; i++) {
        Fixup *f = &cg->fixups[i];
        char name[96];
        u32 site_rva = t_rva_of(cg, (SecId)f->sec) + f->off;
        u32 target_rva = t_rva_of(cg, (SecId)cg->labels[f->label].sec) +
                         cg->labels[f->label].off;
        u8 *site = (u8 *)img + 0x200;
        SecId s;
        for (s = SEC_TEXT; s < (SecId)f->sec; s++)
            site += (( (u32)cg->sec[s].used + 0x1FFu) & ~0x1FFu);
        site += f->off;
        sprintf(name, "%s: fixup %u resolved (kind %u)", tag, i, f->kind);
        if (f->kind == FX_REL32_BR || f->kind == FX_REL32_RIP) {
            u32 rel = rd32(site);
            ck((u32)((u64)site_rva + 4 + rel) == target_rva, name);
        } else {
            sprintf(name, "%s: fixup %u ABS64 value", tag, i);
            ck(rd64(site) == (u64)0x10000000u + target_rva + f->addend, name);
        }
        sprintf(name, "%s: fixup %u label defined", tag, i);
        ck(cg->labels[f->label].defined == 1, name);
    }
}

/* ---- MIN: fn main() -> i32 { return 42; } ---- */

static const char MIN_SRC[] = "fn main() -> i32 { return 42; }";

static void test_min(void)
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
    ti32 = ty_prim(PR_I32);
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

/* ---- RICH: calls, globals, if, narrow types, pointer indexing ---- */

static const char RICH_SRC[] =
    "fn add2(x: u64, y: u64) -> u64 {\n"
    "    let lo: u8 = x as u8;\n"
    "    let hi: u8 = y as u8;\n"
    "    return lo as u64 + hi as u64 + 1;\n"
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

static void test_rich(void)
{
    Codegen cg;
    const Program *p;
    Type *tu64 = NULL, *tu8 = NULL, *ti32 = NULL, *tpu8 = NULL, *ttbl = NULL;
    Decl *list[4];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 t_off;

    reset_pool();
    t_src = (const u8 *)RICH_SRC;
    tu64 = ty_prim(PR_U64);
    tu8 = ty_prim(PR_U8);
    ti32 = ty_prim(PR_I32);
    ttbl = ty_array(4, tu8);
    tpu8 = ty_ptr(ttbl);

    /* fn add2(x: u64, y: u64) -> u64 { ... } */
    {
        Param *pl = &params[n_params];
        params[n_params++] = (Param){ sl("(x:", 1, 1), tu64 };
        params[n_params++] = (Param){ sl(", y:", 2, 1), tu64 };
        {
            Stmt *l1 = st_let("let lo", 4, 2, tu8, e_cast(tu8, e_ident("(x:", 1, 1)), 0);
            Stmt *l2 = st_let("let hi", 4, 2, tu8, e_cast(tu8, e_ident(", y:", 2, 1)), 0);
            Expr *sum = e_bin(B_ADD,
                              e_bin(B_ADD, e_cast(tu64, e_ident("lo", 0, 2)),
                                    e_cast(tu64, e_ident("hi", 0, 2))),
                              e_int(1));
            Stmt *r = st_ret(sum);
            Stmt *lst[3];
            lst[0] = l1; lst[1] = l2; lst[2] = r;
            list[0] = d_fn("fn add2", 3, 4, tu64, pl, 2, blk(lst, 3));
        }
    }
    /* fn main() -> i32 { ... } */
    {
        Expr *a0 = e_int(2), *a1 = e_int(40);
        Expr *args[2];
        args[0] = a0; args[1] = a1;
        {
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
                /* put the return INTO the then-block */
                s3->u.ifsel.then_blk = blk(&r1, 1);
            }
            Stmt *r0 = st_ret(e_int(0));
            Stmt *lst[5];
            lst[0] = s0; lst[1] = s1; lst[2] = s2; lst[3] = s3; lst[4] = r0;
            list[1] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 5));
        }
    }
    /* globals after the functions: order is irrelevant (syntax.md §2) */
    list[2] = d_let("COUNT", 0, 5, tu64, e_int(7), 1);
    {
        Expr *e1 = e_int(1), *e2 = e_int(2), *e3 = e_int(3), *e4 = e_int(4);
        Expr *els[4];
        els[0] = e1; els[1] = e2; els[2] = e3; els[3] = e4;
        list[3] = d_let("TBL", 0, 3, ttbl, e_array(els, 4), 0);
    }
    p = prog(list, 4);

    codegen_init(&cg, p, &target_uefi, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "rich: codegen succeeds");
        fprintf(stderr, "  rich err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    ck(cg.nlabels == 7, "rich: 7 labels (start, 2 fns, 2 globals, 2 branch)");
        ck(cg.nfixups == 6, "rich: 6 fixups (2 calls, 3 RIP globals, 1 branch)");
    ck(cg.fixups[0].kind == FX_REL32_BR && cg.fixups[0].label == 2,
       "rich: stub calls main");
    /* .data: COUNT = 7; .rodata: TBL = 1 2 3 4 */
    ck(cg.sec[SEC_DATA].used == 8 && cg.sec[SEC_DATA].base[0] == 7,
       "rich: .data holds COUNT = 7");
    ck(cg.sec[SEC_RODATA].used == 4 && cg.sec[SEC_RODATA].base[0] == 1 &&
       cg.sec[SEC_RODATA].base[1] == 2 && cg.sec[SEC_RODATA].base[2] == 3 &&
       cg.sec[SEC_RODATA].base[3] == 4, "rich: .rodata holds TBL = 1 2 3 4");

    /* add2 prologue: frame = 32 locals + 24 temps -> F = 56 (8 mod 16) */
    text = cg.sec[SEC_TEXT].base;
    t_off = 14;                            /* after the entry stub */
    ck(byte_at(text, t_off, 0x48) && byte_at(text, t_off + 1, 0x83) &&
       byte_at(text, t_off + 2, 0xEC) && byte_at(text, t_off + 3, 0x58),
       "rich: add2 sub rsp,88");
    ck(byte_at(text, t_off + 4, 0x48) && byte_at(text, t_off + 5, 0x89) &&
       byte_at(text, t_off + 6, 0x4C) && byte_at(text, t_off + 7, 0x24) &&
       byte_at(text, t_off + 8, 0x00),
       "rich: add2 spills x = mov [rsp],rcx");
    ck(byte_at(text, t_off + 9, 0x48) && byte_at(text, t_off + 10, 0x89) &&
       byte_at(text, t_off + 11, 0x54) && byte_at(text, t_off + 12, 0x24) &&
       byte_at(text, t_off + 13, 0x08),
       "rich: add2 spills y = mov [rsp+8],rdx");
    /* narrow canonical forms and loads, located by pattern */
    {
        u32 i;
        int found_zx = 0, found_ld = 0, found_imm = 0;
        for (i = 0; i + 6 < cg.sec[SEC_TEXT].used; i++) {
            if (text[i] == 0x48 && text[i + 1] == 0x0F && text[i + 2] == 0xB6 &&
                text[i + 3] == 0xC0)
                found_zx = 1;                       /* movzx rax, al */
            if (text[i] == 0x48 && text[i + 1] == 0x0F && text[i + 2] == 0xB6 &&
                text[i + 3] == 0x44 && text[i + 4] == 0x24 && text[i + 5] == 0x10)
                found_ld = 1;                       /* movzx rax, byte [rsp+16] */
            if (text[i] == 0xB9 && text[i + 1] == 0x01 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_imm = 1;                      /* mov ecx,1 (pure literal) */
        }
        ck(found_zx, "rich: x as u8 = movzx rax,al");
        ck(found_ld, "rich: lo load = movzx rax,byte [rsp+16]");
        ck(found_imm, "rich: pure literal 1 = mov ecx,1");
    }

    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "rich: pe_write succeeds");
    if (msg) ck(0, msg);
    check_fixups(&cg, img, "rich");
    ck(rd16(img + 0x46) == 3, "rich: still 3 sections (no ABS64 in v0.1)");
    ck(rd32(img + 0x58 + 8) == 0x400, "rich: SizeOfInitializedData = rodata+data");
    ck(rd32(img + 0x148 + 80 + 12) ==
       t_rva_of(&cg, SEC_DATA), "rich: .data RVA matches layout");
    /* COUNT's byte image lives at the start of .data */
    {
        u32 data_off = 0x200;
        SecId s;
        for (s = SEC_TEXT; s < SEC_DATA; s++)
            data_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
        ck(img[data_off] == 7 && img[data_off + 1] == 0,
           "rich: COUNT image in the .data raw bytes");
    }
}

/* ---- FOLD: constant folding rules of syntax.md §6.3 / §8.6 ---- */

static const char FOLD_SRC[] =
    "fn main() -> i32 {\n"
    "    let x: u64 = (1 << 70) as u32;\n"
    "    let y: u8 = 300 as u8 + 12;\n"
    "    let n: i16 = -5;\n"
    "    let z: u64 = 1 << 40;\n"
    "    return y as i32;\n"
    "}\n";

static void test_fold(void)
{
    Codegen cg;
    const Program *p;
    Decl *list[1];
    Type *tu64 = NULL, *tu8 = NULL, *ti16 = NULL, *ti32 = NULL;
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;

    reset_pool();
    t_src = (const u8 *)FOLD_SRC;
    tu64 = ty_prim(PR_U64);
    tu8 = ty_prim(PR_U8);
    ti16 = ty_prim(PR_I16);
    ti32 = ty_prim(PR_I32);
    {
        Type *tu32 = ty_prim(PR_U32);
        Stmt *l[5];
        l[0] = st_let("let x", 4, 1, tu64,
                      e_cast(tu32, e_bin(B_SHL, e_int(1), e_int(70))), 0);
        l[1] = st_let("let y", 4, 1, tu8,
                      e_bin(B_ADD, e_cast(tu8, e_int(300)), e_int(12)), 0);
        l[2] = st_let("let n", 4, 1, ti16, e_un(U_NEG, e_int(5)), 0);
        l[3] = st_let("let z", 4, 1, tu64, e_bin(B_SHL, e_int(1), e_int(40)), 0);
        l[4] = st_ret(e_cast(ti32, e_ident("y", 0, 1)));
        list[0] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(l, 5));
    }
    p = prog(list, 1);

    codegen_init(&cg, p, &target_uefi, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "fold: codegen succeeds");
        fprintf(stderr, "  fold err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    text = cg.sec[SEC_TEXT].base;
    /* (1 << 70) as u32 folds to 0 (unbounded eval, then mod 2^32) */
    {
        u32 i;
        int found = 0;
        for (i = 14; i + 5 < cg.sec[SEC_TEXT].used; i++)
            if (text[i] == 0xB8 && text[i + 1] == 0 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found = 1;
        ck(found, "fold: (1 << 70) as u32 = 0");
    }
    /* 300 as u8 + 12 folds to 56 */
    {
        u32 i;
        int found = 0;
        for (i = 14; i + 5 < cg.sec[SEC_TEXT].used; i++)
            if (text[i] == 0xB8 && text[i + 1] == 56 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found = 1;
        ck(found, "fold: 300 as u8 + 12 = 56");
    }
    /* -5 in i16: canonical 64-bit imm via movabs (48 B8 + imm64) */
    {
        u32 i;
        int found = 0;
        for (i = 14; i + 10 < cg.sec[SEC_TEXT].used; i++)
            if (text[i] == 0x48 && text[i + 1] == 0xB8 &&
                text[i + 2] == 0xFB && text[i + 3] == 0xFF &&
                text[i + 4] == 0xFF && text[i + 5] == 0xFF &&
                text[i + 6] == 0xFF && text[i + 7] == 0xFF &&
                text[i + 8] == 0xFF && text[i + 9] == 0xFF)
                found = 1;
        ck(found, "fold: -5 i16 = movabs canonical");
    }
    /* 1 << 40 stays exact: movabs rax, 2^40 = 0x0000010000000000 */
    {
        u32 i;
        int found = 0;
        for (i = 14; i + 10 < cg.sec[SEC_TEXT].used; i++)
            if (text[i] == 0x48 && text[i + 1] == 0xB8 &&
                text[i + 2] == 0x00 && text[i + 3] == 0x00 &&
                text[i + 4] == 0x00 && text[i + 5] == 0x00 &&
                text[i + 6] == 0x00 && text[i + 7] == 0x01 &&
                text[i + 8] == 0x00 && text[i + 9] == 0x00)
                found = 1;
        ck(found, "fold: 1 << 40 exact in u64");
    }
    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "fold: pe_write succeeds");
    check_fixups(&cg, img, "fold");
    ck(rd32(img + 0x58 + 16) == 0x1000, "fold: entry RVA = 0x1000");
}

/* ---- narrow arithmetic: signed re-extension, shifts, division ---- */

static const char NARROW_SRC[] =
    "fn main() -> i32 {\n"
    "    let mut a: i16 = -3;\n"
    "    let mut b: i16 = 7;\n"
    "    let mut q: i32 = 0;\n"
    "    let mut r: u8 = 200;\n"
    "    a = a * b;\n"
    "    b = b << 1;\n"
    "    q = q / b;\n"
    "    r = r + 100;\n"
    "    return a as i32 + q as i32 + r as i32;\n"
    "}\n";

static void test_narrow(void)
{
    Codegen cg;
    const Program *p;
    Decl *list[1];
    Type *ti16 = NULL, *ti32 = NULL, *tu8 = NULL;
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 i;

    reset_pool();
    t_src = (const u8 *)NARROW_SRC;
    ti16 = ty_prim(PR_I16);
    ti32 = ty_prim(PR_I32);
    tu8 = ty_prim(PR_U8);
    {
        Stmt *all[9], *l[4], *s[4];
        u32 n = 0, k;
        l[0] = st_let("let mut a", 8, 1, ti16, e_un(U_NEG, e_int(3)), 1);
        l[1] = st_let("let mut b", 8, 1, ti16, e_int(7), 1);
        l[2] = st_let("let mut q", 8, 1, ti32, e_int(0), 1);
        l[3] = st_let("let mut r", 8, 1, tu8, e_int(200), 1);
        s[0] = st_assign(e_ident("a", 0, 1),
                         e_bin(B_MUL, e_ident("a", 0, 1), e_ident("b", 0, 1)));
        s[1] = st_assign(e_ident("b", 0, 1),
                         e_bin(B_SHL, e_ident("b", 0, 1), e_int(1)));
        s[2] = st_assign(e_ident("q", 0, 1),
                         e_bin(B_DIV, e_ident("q", 0, 1), e_ident("b", 0, 1)));
        s[3] = st_assign(e_ident("r", 0, 1),
                         e_bin(B_ADD, e_ident("r", 0, 1), e_int(100)));
        for (k = 0; k < 4; k++) all[n++] = l[k];
        for (k = 0; k < 4; k++) all[n++] = s[k];
        all[n++] = st_ret(e_bin(B_ADD,
                                e_bin(B_ADD, e_cast(ti32, e_ident("a", 0, 1)),
                                      e_cast(ti32, e_ident("q", 0, 1))),
                                e_cast(ti32, e_ident("r", 0, 1))));
        list[0] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(all, n));
    }
    p = prog(list, 1);

    codegen_init(&cg, p, &target_uefi, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "narrow: codegen succeeds");
        fprintf(stderr, "  narrow err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    text = cg.sec[SEC_TEXT].base;
    /* i16 multiply re-extends: imul ax,cx (66 0F AF C1) then movsx rax,ax */
    {
        int found_mul = 0, found_ext = 0;
        for (i = 14; i + 5 < cg.sec[SEC_TEXT].used; i++) {
            if (text[i] == 0x66 && text[i + 1] == 0x0F && text[i + 2] == 0xAF &&
                text[i + 3] == 0xC1)
                found_mul = 1;
            if (text[i] == 0x48 && text[i + 1] == 0x63)
                found_ext = 1;                      /* movsxd r64 (i32 re-ext) */
        }
        ck(found_mul, "narrow: i16 mul = imul ax,cx");
        ck(found_ext, "narrow: signed re-extension = movsxd/movsx rax");
    }
    /* i16 shift: count masked to 15 (and ecx,15 = 83 E1 0F), 66 D3 E0 shl ax,cl */
    {
        int found_mask = 0, found_sh = 0;
        for (i = 14; i + 4 < cg.sec[SEC_TEXT].used; i++) {
            if (text[i] == 0x83 && text[i + 1] == 0xE1 && text[i + 2] == 0x0F)
                found_mask = 1;
            if (text[i] == 0x66 && text[i + 1] == 0xD3 && text[i + 2] == 0xE0)
                found_sh = 1;
        }
        ck(found_mask, "narrow: shift count masked to width (and ecx,15)");
        ck(found_sh, "narrow: width-matched shift = shl ax,cl");
    }
    /* signed division: cqo (48 99) then idiv rcx (F7 F9) */
    {
        int found_cqo = 0, found_idiv = 0;
        for (i = 14; i + 3 < cg.sec[SEC_TEXT].used; i++) {
            if (text[i] == 0x48 && text[i + 1] == 0x99) found_cqo = 1;
            if (text[i] == 0xF7 && text[i + 1] == 0xF9) found_idiv = 1;
        }
        ck(found_cqo, "narrow: signed div sign-extends (cqo)");
        ck(found_idiv, "narrow: idiv rcx");
    }
    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "narrow: pe_write succeeds");
    check_fixups(&cg, img, "narrow");
}

/* ---- STRUCT: field addressing, struct globals with padding ---- */

static const char STRUCT_SRC[] =
    "struct Pt { x: u32, y: u32 }\n"
    "fn main() -> i32 {\n"
    "    let mut p: Pt = { x: 1, y: 2 };\n"
    "    p.y = 5;\n"
    "    let q: *Pt = &p;\n"
    "    (*q).x = 9;\n"
    "    return p.x + p.y;\n"
    "}\n"
    "let ORIGIN: Pt = { x: 3, y: 4 };\n"
    "let mut G: Pt = { x: 5, y: 6 };\n"
    "let P0: Pad = { a: 7, b: 9 };\n"
    "struct Pad { a: u8, b: u32 }\n";

static void test_struct(void)
{
    Codegen cg;
    const Program *p;
    Type *tu32 = NULL, *tu8 = NULL, *ti32 = NULL;
    Decl *list[6];
    Field *bf_pad = NULL;
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 i;

    reset_pool();
    t_src = (const u8 *)STRUCT_SRC;
    tu32 = ty_prim(PR_U32);
    tu8 = ty_prim(PR_U8);
    ti32 = ty_prim(PR_I32);

    /* struct Pt { x: u32, y: u32 } and struct Pad { a: u8, b: u32 } */
    {
        Field *pf = &fields[n_fields];
        fields[n_fields++] = *fld("x: u32", 0, 1, tu32);
        fields[n_fields++] = *fld("y: u32", 0, 1, tu32);
        list[0] = d_struct("struct Pt", 7, 2, pf, 2);
    }
    {
        Field *bf = &fields[n_fields];
        fields[n_fields++] = *fld("a: u8", 0, 1, tu8);
        fields[n_fields++] = *fld("b: u32", 0, 1, tu32);
        bf_pad = bf;
    }
    /* fn main() -> i32 { let mut p = {1,2}; p.y = 5; let q = &p; (*q).x = 9;
       return p.x + p.y; } */
    {
        FieldInit *pi = &finits[n_finits];
        finit("x: 1", 0, 1, e_int(1));
        finit("y: 2", 0, 1, e_int(2));
        Stmt *l1 = st_let("let mut p", 8, 1, ty_named("p: Pt", 3, 2),
                          e_struct(&pi, 2), 1);
        Stmt *s1 = st_assign(e_field(e_ident("p.y", 0, 1), "y: u32", 0, 1),
                             e_int(5));
        Stmt *l2 = st_let("let q", 4, 1, ty_ptr(ty_named("q: *Pt", 4, 2)),
                          e_un(U_ADDR, e_ident("&p", 1, 1)), 0);
        Stmt *s2 = st_assign(e_field(e_un(U_DEREF, e_ident("q", 0, 1)),
                                     "x: u32", 0, 1),
                             e_int(9));
        Expr *sum = e_bin(B_ADD, e_field(e_ident("p.x", 0, 1), "x: u32", 0, 1),
                          e_field(e_ident("p.y", 0, 1), "y: u32", 0, 1));
        Stmt *r = st_ret(sum);
        Stmt *lst[5];
        lst[0] = l1; lst[1] = s1; lst[2] = l2; lst[3] = s2; lst[4] = r;
        list[1] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 5));
    }
    /* globals: immutable ORIGIN, mutable G, immutable padded P0 */
    {
        FieldInit *oi = &finits[n_finits];
        finit("x: 3", 0, 1, e_int(3));
        finit("y: 4", 0, 1, e_int(4));
        list[2] = d_let("ORIGIN", 0, 6, ty_named("ORIGIN: Pt", 8, 2),
                        e_struct(&oi, 2), 0);
    }
    {
        FieldInit *gi = &finits[n_finits];
        finit("x: 5", 0, 1, e_int(5));
        finit("y: 6", 0, 1, e_int(6));
        list[3] = d_let("G", 0, 1, ty_named("G: Pt", 3, 2), e_struct(&gi, 2), 1);
    }
    {
        FieldInit *pi = &finits[n_finits];
        finit("a: 7", 0, 1, e_int(7));
        finit("b: 9", 0, 1, e_int(9));
        list[4] = d_let("P0", 0, 2, ty_named("P0: Pad", 4, 3),
                        e_struct(&pi, 2), 0);
    }
    /* Pad's declaration comes last in the source; names resolve in two
       passes, so the decl list keeps the source order */
    list[5] = d_struct("struct Pad", 7, 3, bf_pad, 2);
    p = prog(list, 6);

    codegen_init(&cg, p, &target_uefi, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "struct: codegen succeeds");
        fprintf(stderr, "  struct err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    ck(cg.nlabels == 5, "struct: 5 labels (start, main, 3 globals)");

    /* .rodata: ORIGIN = 3,4 then P0 with interior padding 07 00 00 00 09... */
    ck(cg.sec[SEC_RODATA].used == 16, "struct: .rodata holds two 8-byte globals");
    ck(cg.sec[SEC_RODATA].base[0] == 3 && cg.sec[SEC_RODATA].base[4] == 4,
       "struct: ORIGIN fields at their offsets");
    ck(cg.sec[SEC_RODATA].base[8] == 7 && cg.sec[SEC_RODATA].base[9] == 0 &&
       cg.sec[SEC_RODATA].base[10] == 0 && cg.sec[SEC_RODATA].base[11] == 0 &&
       cg.sec[SEC_RODATA].base[12] == 9 && cg.sec[SEC_RODATA].base[15] == 0,
       "struct: P0 padding bytes are present and zero (a@0, b@4)");
    /* .data: G = 5,6 */
    ck(cg.sec[SEC_DATA].used == 8 && cg.sec[SEC_DATA].base[0] == 5 &&
       cg.sec[SEC_DATA].base[4] == 6, "struct: G in .data at its offsets");

    /* field addressing (syntax.md §4.6): struct literal values reach RAX
       and store at the field's frame offset; field stores address the
       field as base+offset (lea rcx,[rcx+4] for p.y); (*q).x loads the
       pointer first (mov rcx,[rsp+8]); field reads load at [rax+disp];
       the return adds the two u32 fields */
    text = cg.sec[SEC_TEXT].base;
    {
        int found_i1 = 0, found_i2 = 0, found_off = 0, found_q = 0;
        int found_st = 0, found_ld = 0, found_lea4 = 0, found_add = 0;
        for (i = 14; i + 8 < cg.sec[SEC_TEXT].used; i++) {
            if (text[i] == 0xB8 && text[i + 1] == 1 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_i1 = 1;                       /* mov eax,1 */
            if (text[i] == 0xB8 && text[i + 1] == 2 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_i2 = 1;                       /* mov eax,2 */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x49 &&
                text[i + 3] == 0x04)
                found_off = 1;                      /* lea rcx,[rcx+4] */
            if (text[i] == 0x48 && text[i + 1] == 0x8B && text[i + 2] == 0x4C &&
                text[i + 3] == 0x24 && text[i + 4] == 0x08)
                found_q = 1;                        /* mov rcx,[rsp+8] (q) */
            if (text[i] == 0x89 && text[i + 1] == 0x41 && text[i + 2] == 0x00)
                found_st = 1;                       /* mov [rcx],eax */
            if (text[i] == 0x8B && text[i + 1] == 0x40 && text[i + 2] == 0x00)
                found_ld = 1;                       /* mov eax,[rax] */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x40 &&
                text[i + 3] == 0x04)
                found_lea4 = 1;                     /* lea rax,[rax+4] */
            if (text[i] == 0x01 && text[i + 1] == 0xC8)
                found_add = 1;                      /* add eax,ecx */
        }
        ck(found_i1 && found_i2, "struct: literal values reach RAX");
        ck(found_off, "struct: p.y field addressing = lea rcx,[rcx+4]");
        ck(found_q, "struct: (*q).x loads the pointer");
        ck(found_st, "struct: field stores at the field width");
        ck(found_ld && found_lea4 && found_add,
           "struct: field reads and the u32 add");
    }

    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "struct: pe_write succeeds");
    if (msg) ck(0, msg);
    check_fixups(&cg, img, "struct");
    {
        /* the ORIGIN image bytes inside the serialized .rdata */
        u32 ro_off = 0x200;
        SecId s;
        for (s = SEC_TEXT; s < SEC_RODATA; s++)
            ro_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
        ck(img[ro_off] == 3 && img[ro_off + 4] == 4,
           "struct: ORIGIN bytes in the image");
        ck(img[ro_off + 8] == 7 && img[ro_off + 12] == 9,
           "struct: P0 bytes with padding in the image");
    }
}

int main(void)
{
    test_min();
    test_rich();
    test_fold();
    test_narrow();
    test_struct();
    return g_fail ? 1 : 0;
}
