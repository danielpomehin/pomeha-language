/* test_codegen.c — host unit tests for stage 4 codegen and the PE32+
   writer (own main, style of tests/test_lexer.c, no test framework; the
   PE32+ writer's own layout and .reloc tests are in tests/test_pe.c).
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

/* size_of(T): no runtime code, one folded u64 constant (syntax.md §8.8) */
static Expr *e_size_of(Type *t)
{
    Expr *e = ex(EX_SIZE_OF);
    e->u.size_of.ty = t;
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

static Expr *e_struct(FieldInit *list, u32 n)
{
    Expr *e = ex(EX_STRUCT_LIT);
    u32 i;
    e->u.slit.ninits = n;
    if (n) {
        for (i = 0; i < n; i++) finits[n_finits++] = list[i];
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

/* union declaration: DE_STRUCT with is_union = 1 (ast.md §7.1) */
static Decl *d_union(const char *pat, u32 rel, u32 len, Field *flist, u32 nf)
{
    Decl *d = d_struct(pat, rel, len, flist, nf);
    d->is_union = 1;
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

/* ---- byte-pattern scans for the union cases (T36) ---- */

/* index of the first occurrence of pat in buf, or -1 */
static int find_bytes(const u8 *buf, u32 used, const u8 *pat, u32 plen)
{
    u32 i;
    for (i = 0; i + plen <= used; i++) {
        u32 k;
        int ok = 1;
        for (k = 0; k < plen; k++)
            if (buf[i + k] != pat[k]) { ok = 0; break; }
        if (ok) return (int)i;
    }
    return -1;
}

/* occurrences of pat whose preceding byte is none of excl[0..nexcl-1]:
   the narrower store/load encodings are byte-suffixes of the wider
   disp8-0 forms (89 41 00 sits inside 48 89 41 00 and 66 89 41 00), so
   the wider encodings must not count as narrow ones */
static int count_op(const u8 *buf, u32 used, const u8 *pat, u32 plen,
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
static void scan_zero_stores(const u8 *t, u32 used, u32 z[4])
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
        fld("x: u32", 0, 1, tu32);
        fld("y: u32", 0, 1, tu32);
        list[0] = d_struct("struct Pt", 7, 2, pf, 2);
    }
    {
        Field *bf = &fields[n_fields];
        fld("a: u8", 0, 1, tu8);
        fld("b: u32", 0, 1, tu32);
        bf_pad = bf;
    }
    /* fn main() -> i32 { let mut p = {1,2}; p.y = 5; let q = &p; (*q).x = 9;
       return p.x + p.y; } */
    {
        FieldInit *pi = &finits[n_finits];
        finit("x: 1", 0, 1, e_int(1));
        finit("y: 2", 0, 1, e_int(2));
        Stmt *l1 = st_let("let mut p", 8, 1, ty_named("p: Pt", 3, 2),
                          e_struct(pi, 2), 1);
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
                        e_struct(oi, 2), 0);
    }
    {
        FieldInit *gi = &finits[n_finits];
        finit("x: 5", 0, 1, e_int(5));
        finit("y: 6", 0, 1, e_int(6));
        list[3] = d_let("G", 0, 1, ty_named("G: Pt", 3, 2), e_struct(gi, 2), 1);
    }
    {
        FieldInit *pi = &finits[n_finits];
        finit("a: 7", 0, 1, e_int(7));
        finit("b: 9", 0, 1, e_int(9));
        list[4] = d_let("P0", 0, 2, ty_named("P0: Pad", 4, 3),
                        e_struct(pi, 2), 0);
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

/* ---- NEST: nested struct literals (T24 codegen): field addressing and
   folded global images ---- */

static const char NEST_SRC[] =
    "struct In { a: u32, b: u32 }\n"
    "struct Out { i: In, c: u32, d: u32 }\n"
    "fn main() -> i32 {\n"
    "    let mut o: Out = { i: { a: 1, b: 2 }, c: 3, d: 4 };\n"
    "    o.i.b = 5;\n"
    "    return o.i.a + o.i.b + o.c;\n"
    "}\n"
    "let G1: Out = { i: { a: 7, b: 8 }, c: 9, d: 10 };\n"
    "let mut G2: Out = { i: { a: 11, b: 12 }, c: 13, d: 14 };\n";

static void test_nest(void)
{
    Codegen cg;
    const Program *p;
    Type *tu32 = NULL, *ti32 = NULL, *tin = NULL;
    Decl *list[5];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 i;

    reset_pool();
    t_src = (const u8 *)NEST_SRC;
    tu32 = ty_prim(PR_U32);
    ti32 = ty_prim(PR_I32);
    tin = ty_named("In", 0, 2);            /* the In type of Out's field i */

    /* struct In { a: u32, b: u32 }: a@0, b@4, size 8 */
    {
        Field *inf = &fields[n_fields];
        fld("a: u32", 0, 1, tu32);
        fld("b: u32", 0, 1, tu32);
        list[0] = d_struct("struct In", 7, 2, inf, 2);
    }
    /* struct Out { i: In, c: u32, d: u32 }: i@0 (8 bytes), c@8, d@12, size 16 */
    {
        Field *ouf = &fields[n_fields];
        fld("i: In", 0, 1, tin);
        fld("c: u32", 0, 1, tu32);
        fld("d: u32", 0, 1, tu32);
        list[1] = d_struct("struct Out", 7, 3, ouf, 3);
    }
    /* fn main: nested literal { i: { a: 1, b: 2 }, c: 3, d: 4 } into the
       frame slot, nested field store o.i.b = 5, nested field reads in the
       return sum */
    {
        FieldInit *ii, *oi;
        Expr *inner, *lit;
        Stmt *l1, *s1, *r;
        Expr *ra, *rb, *rc;
        Stmt *lst[3];
        ii = &finits[n_finits];
        finit("a: 1", 0, 1, e_int(1));
        finit("b: 2", 0, 1, e_int(2));
        inner = e_struct(ii, 2);
        oi = &finits[n_finits];
        finit("i: {", 0, 1, inner);
        finit("c: 3", 0, 1, e_int(3));
        finit("d: 4", 0, 1, e_int(4));
        lit = e_struct(oi, 3);
        l1 = st_let("let mut o", 8, 1, ty_named("o: Out", 3, 3), lit, 1);
        s1 = st_assign(e_field(e_field(e_ident("o.i", 0, 1), "i: In", 0, 1),
                               "i.b", 2, 1),
                       e_int(5));
        ra = e_field(e_field(e_ident("o.i", 0, 1), "i: In", 0, 1), "i.a", 2, 1);
        rb = e_field(e_field(e_ident("o.i", 0, 1), "i: In", 0, 1), "i.b", 2, 1);
        rc = e_field(e_ident("o.c", 0, 1), "c: u32", 0, 1);
        r = st_ret(e_bin(B_ADD, e_bin(B_ADD, ra, rb), rc));
        lst[0] = l1; lst[1] = s1; lst[2] = r;
        list[2] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 3));
    }
    /* immutable G1 into .rodata, mutable G2 into .data */
    {
        FieldInit *ii, *oi;
        Expr *inner, *lit;
        ii = &finits[n_finits];
        finit("a: 7", 0, 1, e_int(7));
        finit("b: 8", 0, 1, e_int(8));
        inner = e_struct(ii, 2);
        oi = &finits[n_finits];
        finit("i: {", 0, 1, inner);
        finit("c: 9", 0, 1, e_int(9));
        finit("d: 10", 0, 1, e_int(10));
        lit = e_struct(oi, 3);
        list[3] = d_let("G1", 0, 2, ty_named("G1: Out", 4, 3), lit, 0);
    }
    {
        FieldInit *ii, *oi;
        Expr *inner, *lit;
        ii = &finits[n_finits];
        finit("a: 11", 0, 1, e_int(11));
        finit("b: 12", 0, 1, e_int(12));
        inner = e_struct(ii, 2);
        oi = &finits[n_finits];
        finit("i: {", 0, 1, inner);
        finit("c: 13", 0, 1, e_int(13));
        finit("d: 14", 0, 1, e_int(14));
        lit = e_struct(oi, 3);
        list[4] = d_let("G2", 0, 2, ty_named("G2: Out", 4, 3), lit, 1);
    }
    p = prog(list, 5);

    codegen_init(&cg, p, &target_uefi, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "nest: codegen succeeds");
        fprintf(stderr, "  nest err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    ck(cg.nlabels == 4, "nest: 4 labels (start, main, 2 globals)");
    ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR,
       "nest: only the stub call fixup");

    /* folded global images: i@0 (a@0, b@4), c@8, d@12 — 16 bytes per
       global, no interior or inter-global padding at this size */
    ck(cg.sec[SEC_RODATA].used == 16, "nest: .rodata holds G1, 16 bytes");
    ck(cg.sec[SEC_RODATA].base[0] == 7 && cg.sec[SEC_RODATA].base[4] == 8 &&
       cg.sec[SEC_RODATA].base[8] == 9 && cg.sec[SEC_RODATA].base[12] == 10,
       "nest: G1 nested literal folded at field offsets");
    ck(cg.sec[SEC_DATA].used == 16, "nest: .data holds G2, 16 bytes");
    ck(cg.sec[SEC_DATA].base[0] == 11 && cg.sec[SEC_DATA].base[4] == 12 &&
       cg.sec[SEC_DATA].base[8] == 13 && cg.sec[SEC_DATA].base[12] == 14,
       "nest: G2 nested literal folded at field offsets");

    /* field addressing: each literal value reaches RAX (mov eax,imm32),
       u32 field stores walk the running base with lea rcx,[rcx+4] per
       nonzero step and store mov [rcx],eax; nested reads lea rax,[rax+d]
       per step and load mov eax,[rax] */
    text = cg.sec[SEC_TEXT].base;
    {
        int found_v1 = 0, found_v2 = 0, found_v3 = 0, found_v4 = 0, found_v5 = 0;
        int found_ls4 = 0, found_st = 0, found_lr4 = 0, found_lr8 = 0, found_ld = 0;
        for (i = 14; i + 5 < cg.sec[SEC_TEXT].used; i++) {
            if (text[i] == 0xB8 && text[i + 1] == 1 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_v1 = 1;                       /* mov eax,1 (i.a) */
            if (text[i] == 0xB8 && text[i + 1] == 2 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_v2 = 1;                       /* mov eax,2 (i.b) */
            if (text[i] == 0xB8 && text[i + 1] == 3 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_v3 = 1;                       /* mov eax,3 (c) */
            if (text[i] == 0xB8 && text[i + 1] == 4 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_v4 = 1;                       /* mov eax,4 (d) */
            if (text[i] == 0xB8 && text[i + 1] == 5 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_v5 = 1;                       /* mov eax,5 (o.i.b) */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x49 &&
                text[i + 3] == 0x04)
                found_ls4 = 1;                      /* lea rcx,[rcx+4] */
            if (text[i] == 0x89 && text[i + 1] == 0x41 && text[i + 2] == 0x00)
                found_st = 1;                       /* mov [rcx],eax */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x40 &&
                text[i + 3] == 0x04)
                found_lr4 = 1;                      /* lea rax,[rax+4] (o.i.b) */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x40 &&
                text[i + 3] == 0x08)
                found_lr8 = 1;                      /* lea rax,[rax+8] (o.c) */
            if (text[i] == 0x8B && text[i + 1] == 0x40 && text[i + 2] == 0x00)
                found_ld = 1;                       /* mov eax,[rax] */
        }
        ck(found_v1 && found_v2 && found_v3 && found_v4,
           "nest: literal values 1-4 reach RAX");
        ck(found_v5, "nest: o.i.b store value 5 reaches RAX");
        ck(found_ls4, "nest: field store steps = lea rcx,[rcx+4]");
        ck(found_st, "nest: u32 field stores = mov [rcx],eax");
        ck(found_lr4 && found_lr8, "nest: nested read addressing = lea rax,[rax+4/8]");
        ck(found_ld, "nest: nested field loads = mov eax,[rax]");
    }

    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "nest: pe_write succeeds");
    if (msg) ck(0, msg);
    check_fixups(&cg, img, "nest");
    {
        u32 ro_off = 0x200, data_off;
        SecId s;
        for (s = SEC_TEXT; s < SEC_RODATA; s++)
            ro_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
        ck(img[ro_off] == 7 && img[ro_off + 4] == 8 && img[ro_off + 8] == 9 &&
           img[ro_off + 12] == 10, "nest: G1 bytes in the serialized .rdata");
        data_off = ro_off + (((u32)cg.sec[SEC_RODATA].used + 0x1FFu) & ~0x1FFu);
        ck(img[data_off] == 11 && img[data_off + 4] == 12 &&
           img[data_off + 8] == 13 && img[data_off + 12] == 14,
           "nest: G2 bytes in the serialized .data");
    }
}

/* ---- ARR: array-of-struct literals (T24 codegen): element stride
   addressing and folded global images ---- */

static const char ARR_SRC[] =
    "struct Pt { x: u32, y: u32 }\n"
    "fn main() -> i32 {\n"
    "    let mut ps: [3]Pt = [{ x: 1, y: 2 }, { x: 3, y: 4 }, { x: 5, y: 6 }];\n"
    "    ps[1].y = 7;\n"
    "    return ps[0].x + ps[2].y;\n"
    "}\n"
    "let PTS: [3]Pt = [{ x: 9, y: 10 }, { x: 11, y: 12 }, { x: 13, y: 14 }];\n"
    "let mut GP: [2]Pt = [{ x: 15, y: 16 }, { x: 17, y: 18 }];\n";

static void test_arr(void)
{
    Codegen cg;
    const Program *p;
    Type *tu32 = NULL, *ti32 = NULL, *tpt = NULL, *tarr3 = NULL, *tarr2 = NULL;
    Decl *list[4];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 i;

    reset_pool();
    t_src = (const u8 *)ARR_SRC;
    tu32 = ty_prim(PR_U32);
    ti32 = ty_prim(PR_I32);
    tpt = ty_named("Pt", 0, 2);
    tarr3 = ty_array(3, tpt);
    tarr2 = ty_array(2, tpt);

    /* struct Pt { x: u32, y: u32 }: x@0, y@4, size 8 (stride of [n]Pt) */
    {
        Field *pf = &fields[n_fields];
        fld("x: u32", 0, 1, tu32);
        fld("y: u32", 0, 1, tu32);
        list[0] = d_struct("struct Pt", 7, 2, pf, 2);
    }
    /* fn main: [3]Pt literal into the frame slot, ps[1].y = 7 through the
       element index, reads ps[0].x and ps[2].y in the return sum */
    {
        FieldInit *pi0, *pi1, *pi2;
        Expr *e0, *e1, *e2;
        Expr *elems[3], *lit;
        Stmt *l1, *s1, *r;
        Expr *r0, *r2;
        Stmt *lst[3];
        pi0 = &finits[n_finits];
        finit("x: 1", 0, 1, e_int(1));
        finit("y: 2", 0, 1, e_int(2));
        e0 = e_struct(pi0, 2);
        pi1 = &finits[n_finits];
        finit("x: 3", 0, 1, e_int(3));
        finit("y: 4", 0, 1, e_int(4));
        e1 = e_struct(pi1, 2);
        pi2 = &finits[n_finits];
        finit("x: 5", 0, 1, e_int(5));
        finit("y: 6", 0, 1, e_int(6));
        e2 = e_struct(pi2, 2);
        elems[0] = e0; elems[1] = e1; elems[2] = e2;
        lit = e_array(elems, 3);
        l1 = st_let("let mut ps", 8, 2, tarr3, lit, 1);
        s1 = st_assign(e_field(e_index(e_ident("ps[1]", 0, 2), e_int(1)),
                               "[1].y", 4, 1),
                       e_int(7));
        r0 = e_field(e_index(e_ident("ps[0]", 0, 2), e_int(0)),
                     "[0].x", 4, 1);
        r2 = e_field(e_index(e_ident("ps[2]", 0, 2), e_int(2)),
                     "[2].y", 4, 1);
        r = st_ret(e_bin(B_ADD, r0, r2));
        lst[0] = l1; lst[1] = s1; lst[2] = r;
        list[1] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 3));
    }
    /* immutable PTS into .rodata, mutable GP into .data */
    {
        Expr *elems[3], *lit;
        u32 k, v;
        for (k = 0; k < 3; k++) {
            FieldInit *pi = &finits[n_finits];
            v = (u32)(9 + k * 2);
            finit("x: 9", 0, 1, e_int(v));
            finit("y: 10", 0, 1, e_int(v + 1));
            elems[k] = e_struct(pi, 2);
        }
        lit = e_array(elems, 3);
        list[2] = d_let("PTS", 0, 3, tarr3, lit, 0);
    }
    {
        Expr *elems[2], *lit;
        u32 k, v;
        for (k = 0; k < 2; k++) {
            FieldInit *pi = &finits[n_finits];
            v = (u32)(15 + k * 2);
            finit("x: 15", 0, 1, e_int(v));
            finit("y: 16", 0, 1, e_int(v + 1));
            elems[k] = e_struct(pi, 2);
        }
        lit = e_array(elems, 2);
        list[3] = d_let("GP", 0, 2, tarr2, lit, 1);
    }
    p = prog(list, 4);

    codegen_init(&cg, p, &target_uefi, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "arr: codegen succeeds");
        fprintf(stderr, "  arr err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    ck(cg.nlabels == 4, "arr: 4 labels (start, main, 2 globals)");
    ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR,
       "arr: only the stub call fixup");

    /* folded global images: elements at stride 8 (x@k*8, y@k*8+4), PTS 24
       bytes, GP 16 bytes, no interior or inter-global padding */
    ck(cg.sec[SEC_RODATA].used == 24, "arr: .rodata holds PTS, 24 bytes");
    ck(cg.sec[SEC_RODATA].base[0] == 9 && cg.sec[SEC_RODATA].base[4] == 10 &&
       cg.sec[SEC_RODATA].base[8] == 11 && cg.sec[SEC_RODATA].base[12] == 12 &&
       cg.sec[SEC_RODATA].base[16] == 13 && cg.sec[SEC_RODATA].base[20] == 14,
       "arr: PTS folded at element strides and field offsets");
    ck(cg.sec[SEC_DATA].used == 16, "arr: .data holds GP, 16 bytes");
    ck(cg.sec[SEC_DATA].base[0] == 15 && cg.sec[SEC_DATA].base[4] == 16 &&
       cg.sec[SEC_DATA].base[8] == 17 && cg.sec[SEC_DATA].base[12] == 18,
       "arr: GP folded at element strides and field offsets");

    /* element addressing: the frame literal walks element and field steps
       with lea rcx,[rcx+4]; ps[1].y = 7 adds the index step lea rcx,[rcx+8]
       before the field step; reads lea rax,[rax+d] then mov eax,[rax] */
    text = cg.sec[SEC_TEXT].base;
    {
        int found_v[8];
        int found_ls4 = 0, found_ls8 = 0, found_st = 0;
        int found_lr16 = 0, found_lr4 = 0, found_ld = 0;
        u32 v;
        for (v = 1; v <= 7; v++) found_v[v - 1] = 0;
        for (i = 14; i + 5 < cg.sec[SEC_TEXT].used; i++) {
            for (v = 1; v <= 7; v++)
                if (text[i] == 0xB8 && text[i + 1] == v && text[i + 2] == 0 &&
                    text[i + 3] == 0 && text[i + 4] == 0)
                    found_v[v - 1] = 1;             /* mov eax,v */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x49 &&
                text[i + 3] == 0x04)
                found_ls4 = 1;                      /* lea rcx,[rcx+4] */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x49 &&
                text[i + 3] == 0x08)
                found_ls8 = 1;                      /* lea rcx,[rcx+8] (elem 1) */
            if (text[i] == 0x89 && text[i + 1] == 0x41 && text[i + 2] == 0x00)
                found_st = 1;                       /* mov [rcx],eax */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x40 &&
                text[i + 3] == 0x10)
                found_lr16 = 1;                     /* lea rax,[rax+16] (elem 2) */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x40 &&
                text[i + 3] == 0x04)
                found_lr4 = 1;                      /* lea rax,[rax+4] (.y) */
            if (text[i] == 0x8B && text[i + 1] == 0x40 && text[i + 2] == 0x00)
                found_ld = 1;                       /* mov eax,[rax] */
        }
        for (v = 1; v <= 7; v++)
            ck(found_v[v - 1], "arr: element literal value reaches RAX");
        ck(found_ls4, "arr: literal field steps = lea rcx,[rcx+4]");
        ck(found_ls8, "arr: index step ps[1] = lea rcx,[rcx+8]");
        ck(found_st, "arr: u32 element field stores = mov [rcx],eax");
        ck(found_lr16, "arr: read index step ps[2] = lea rax,[rax+16]");
        ck(found_lr4, "arr: read field step .y = lea rax,[rax+4]");
        ck(found_ld, "arr: element field loads = mov eax,[rax]");
    }

    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "arr: pe_write succeeds");
    if (msg) ck(0, msg);
    check_fixups(&cg, img, "arr");
    {
        u32 ro_off = 0x200, data_off;
        SecId s;
        for (s = SEC_TEXT; s < SEC_RODATA; s++)
            ro_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
        ck(img[ro_off] == 9 && img[ro_off + 4] == 10 && img[ro_off + 8] == 11 &&
           img[ro_off + 12] == 12 && img[ro_off + 16] == 13 &&
           img[ro_off + 20] == 14, "arr: PTS bytes in the serialized .rdata");
        data_off = ro_off + (((u32)cg.sec[SEC_RODATA].used + 0x1FFu) & ~0x1FFu);
        ck(img[data_off] == 15 && img[data_off + 4] == 16 &&
           img[data_off + 8] == 17 && img[data_off + 12] == 18,
           "arr: GP bytes in the serialized .data");
    }
}

/* ---- UNION: union literals (zero-then-store) and flat member access on
   both targets (T36; emission rules in codegen.h union block, ast.md §7.1).
   Members overlap at offset 0, so the field-step leas of the struct path
   are absent; every local literal zeroes the full union size first as
   immediate-to-memory stores of the largest width that fits ---- */

static const char UNION_SRC[] =
    "struct S { x: u32, y: u32 }\n"
    "union Big { w: u64, s: S }\n"
    "union V { a: [3]u8, b: u16 }\n"
    "union W { d: u32, q: u16 }\n"
    "fn main() -> i32 {\n"
    "    let mut g: Big = { w: 5 };\n"
    "    let mut v: V = { b: 7 };\n"
    "    let mut w: W = { d: 90 };\n"
    "    g.w = 12;\n"
    "    v.b = 34;\n"
    "    w.q = 3;\n"
    "    let p: *Big = &g;\n"
    "    (*p).w = 21;\n"
    "    let r16: u16 = v.b;\n"
    "    return (w.d + r16 as u32) as i32;\n"
    "}\n"
    "let GB: Big = { w: 46 };\n"
    "let mut GB2: Big = { w: 51 };\n"
    "let GV: V = { a: [1, 2, 3] };\n"
    "let GW: W = { q: 300 };\n";

static void test_union(void)
{
    Codegen cg;
    const Program *p;
    Type *tu8 = NULL, *tu16 = NULL, *tu32 = NULL, *tu64 = NULL, *ti32 = NULL;
    Decl *list[9];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 t;

    /* exclusions for narrow-form counts: wider 8/16-bit encodings */
    static const u8 ex4866[2] = { 0x48, 0x66 };
    static const u8 ex48[1] = { 0x48 };
    /* store encodings, width 8/4/2: disp8-0, no-displacement and
       frame-slot SIB forms (the literal member store targets the
       binding's own [rsp+d] slot: the SIB form of the same width-store) */
    static const u8 st64a[4] = { 0x48, 0x89, 0x41, 0x00 };
    static const u8 st64b[3] = { 0x48, 0x89, 0x01 };
    static const u8 st64c[4] = { 0x48, 0x89, 0x44, 0x24 };
    static const u8 st32a[3] = { 0x89, 0x41, 0x00 };
    static const u8 st32b[2] = { 0x89, 0x01 };
    static const u8 st32c[3] = { 0x89, 0x44, 0x24 };
    static const u8 st16a[4] = { 0x66, 0x89, 0x41, 0x00 };
    static const u8 st16b[3] = { 0x66, 0x89, 0x01 };
    static const u8 st16c[4] = { 0x66, 0x89, 0x44, 0x24 };
    /* load encodings, width 4/2: the u32 load keeps the plain mov (32-bit
       ops zero the top half), the u16 load is the canonical zero-extend */
    static const u8 ld32a[3] = { 0x8B, 0x40, 0x00 };
    static const u8 ld32b[2] = { 0x8B, 0x00 };
    static const u8 ld16a[5] = { 0x48, 0x0F, 0xB7, 0x40, 0x00 };
    static const u8 ld16b[4] = { 0x48, 0x0F, 0xB7, 0x00 };
    /* self-step leas (union members sit at offset 0: none may appear) */
    static const u8 lerr_d8[3] = { 0x48, 0x8D, 0x40 };
    static const u8 lerr_d32[3] = { 0x48, 0x8D, 0x80 };
    static const u8 lers_d8[3] = { 0x48, 0x8D, 0x49 };
    static const u8 lers_d32[3] = { 0x48, 0x8D, 0x88 };
    /* pointer load for (*p).w: mov rcx,[rsp+d] */
    static const u8 ldpr_d8[4] = { 0x48, 0x8B, 0x4C, 0x24 };
    static const u8 ldpr_d32[4] = { 0x48, 0x8B, 0x8C, 0x24 };
    static const u8 add32[2] = { 0x01, 0xC8 };

    reset_pool();
    t_src = (const u8 *)UNION_SRC;
    tu8 = ty_prim(PR_U8);
    tu16 = ty_prim(PR_U16);
    tu32 = ty_prim(PR_U32);
    tu64 = ty_prim(PR_U64);
    ti32 = ty_prim(PR_I32);

    /* struct S { x: u32, y: u32 }: x@0, y@4, size 8 (Big's composite member) */
    {
        Field *sf = &fields[n_fields];
        fld("x: u32", 0, 1, tu32);
        fld("y: u32", 0, 1, tu32);
        list[0] = d_struct("struct S", 7, 1, sf, 2);
    }
    /* union Big { w: u64, s: S }: both members at offset 0, align 8, size 8 */
    {
        Field *bf = &fields[n_fields];
        fld("w: u64", 0, 1, tu64);
        fld("s: S", 0, 1, ty_named("s: S", 3, 1));
        list[1] = d_union("union Big", 6, 3, bf, 2);
    }
    /* union V { a: [3]u8, b: u16 }: the ast.md §7.1 example, size 4 align 2 */
    {
        Field *vf = &fields[n_fields];
        fld("a: [3]u8", 0, 1, ty_array(3, tu8));
        fld("b: u16", 0, 1, tu16);
        list[2] = d_union("union V", 6, 1, vf, 2);
    }
    /* union W { d: u32, q: u16 }: size 4 align 4 */
    {
        Field *wf = &fields[n_fields];
        fld("d: u32", 0, 1, tu32);
        fld("q: u16", 0, 1, tu16);
        list[3] = d_union("union W", 6, 1, wf, 2);
    }
    /* fn main: three union literals into fresh frame slots (zero-then-store),
       flat member stores at offset 0, one member store through a pointer,
       one plain member read into a u16 local, one u32 member read */
    {
        FieldInit *gi, *vi, *wi;
        Stmt *l1, *l2, *l3, *s1, *s2, *s3, *lp, *s4, *lq, *lr;
        Stmt *lst[10];
        gi = &finits[n_finits];
        finit("w: 5", 0, 1, e_int(5));
        l1 = st_let("let mut g", 8, 1, ty_named("g: Big", 3, 3),
                    e_struct(gi, 1), 1);
        vi = &finits[n_finits];
        finit("b: 7", 0, 1, e_int(7));
        l2 = st_let("let mut v", 8, 1, ty_named("v: V", 3, 1),
                    e_struct(vi, 1), 1);
        wi = &finits[n_finits];
        finit("d: 90", 0, 1, e_int(90));
        l3 = st_let("let mut w", 8, 1, ty_named("w: W", 3, 1),
                    e_struct(wi, 1), 1);
        s1 = st_assign(e_field(e_ident("g.w", 0, 1), "w: u64", 0, 1),
                       e_int(12));
        s2 = st_assign(e_field(e_ident("v.b", 0, 1), "b: u16", 0, 1),
                       e_int(34));
        s3 = st_assign(e_field(e_ident("w.q", 0, 1), "q: u16", 0, 1),
                       e_int(3));
        lp = st_let("let p", 4, 1, ty_ptr(ty_named("let p", 8, 3)),
                    e_un(U_ADDR, e_ident("&g", 1, 1)), 0);
        s4 = st_assign(e_field(e_un(U_DEREF, e_ident("let p", 4, 1)),
                               "w: u64", 0, 1), e_int(21));
        lq = st_let("let r16", 4, 3, tu16,
                    e_field(e_ident("v.b", 0, 1), "b: u16", 0, 1), 0);
        lr = st_ret(e_cast(ti32,
                           e_bin(B_ADD,
                                 e_field(e_ident("w.d", 0, 1), "d: u32", 0, 1),
                                 e_cast(tu32, e_ident("r16", 0, 3)))));
        lst[0] = l1; lst[1] = l2; lst[2] = l3; lst[3] = s1; lst[4] = s2;
        lst[5] = s3; lst[6] = lp; lst[7] = s4; lst[8] = lq; lst[9] = lr;
        list[4] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 10));
    }
    /* immutable GB into .rodata, mutable GB2 into .data */
    {
        FieldInit *gi;
        gi = &finits[n_finits];
        finit("w: 46", 0, 1, e_int(46));
        list[5] = d_let("GB", 0, 2, ty_named("GB: Big", 4, 3),
                        e_struct(gi, 1), 0);
    }
    {
        FieldInit *gi;
        gi = &finits[n_finits];
        finit("w: 51", 0, 1, e_int(51));
        list[6] = d_let("GB2", 0, 3, ty_named("GB2: Big", 5, 3),
                        e_struct(gi, 1), 1);
    }
    /* GV: array member folded at offset 0, byte 3 is padding */
    {
        FieldInit *gi;
        Expr *els[3];
        Expr *e1 = e_int(1), *e2 = e_int(2), *e3 = e_int(3);
        els[0] = e1; els[1] = e2; els[2] = e3;
        gi = &finits[n_finits];
        finit("a: [1", 0, 1, e_array(els, 3));
        list[7] = d_let("GV", 0, 2, ty_named("GV: V", 4, 1),
                        e_struct(gi, 1), 0);
    }
    {
        FieldInit *gi;
        gi = &finits[n_finits];
        finit("q: 300", 0, 1, e_int(300));
        list[8] = d_let("GW", 0, 2, ty_named("GW: W", 4, 1),
                        e_struct(gi, 1), 0);
    }
    p = prog(list, 9);

    for (t = 0; t < 2; t++) {
        char tag[16];
        u32 z[4];
        int nst64, nst32, nst16, nld32, nld16;

        sprintf(tag, "union %s", t ? "linux" : "uefi");
        codegen_init(&cg, p, t ? &target_linux : &target_uefi, t_src);
        if (codegen_run(&cg) != 0) {
            ck(0, "union: codegen succeeds");
            fprintf(stderr, "  %s err: %s\n", tag,
                    cg.err_msg ? cg.err_msg : "?");
            return;
        }
        ck(cg.nlabels == 6, "union: 6 labels (start, main, 4 globals)");
        ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
           cg.fixups[0].label == 1, "union: only the stub call fixup");

        /* folded global images: member bytes at offset 0, 0 for every
           remaining byte of the union's size (GB 8, GV 4 with byte 3
           padding, GW 4; GB2 alone in .data) */
        ck(cg.sec[SEC_RODATA].used == 16, "union: .rodata holds GB, GV, GW");
        ck(cg.sec[SEC_RODATA].base[0] == 46 && cg.sec[SEC_RODATA].base[1] == 0,
           "union: GB = { w: 46 } fills its 8 bytes");
        ck(cg.sec[SEC_RODATA].base[8] == 1 && cg.sec[SEC_RODATA].base[9] == 2 &&
           cg.sec[SEC_RODATA].base[10] == 3 && cg.sec[SEC_RODATA].base[11] == 0,
           "union: GV array member at offset 0, byte 3 padding zero");
        ck(cg.sec[SEC_RODATA].base[12] == 0x2C && cg.sec[SEC_RODATA].base[13] == 1 &&
           cg.sec[SEC_RODATA].base[14] == 0 && cg.sec[SEC_RODATA].base[15] == 0,
           "union: GW = { q: 300 } little-endian, upper bytes zero");
        ck(cg.sec[SEC_DATA].used == 8 && cg.sec[SEC_DATA].base[0] == 51 &&
           cg.sec[SEC_DATA].base[1] == 0, "union: GB2 = { w: 51 } in .data");

        /* zero-then-store: g (size 8) one 8-byte zero store, v and w
           (size 4) one 4-byte zero store each, no 2/1-byte remnants */
        text = cg.sec[SEC_TEXT].base;
        scan_zero_stores(text, (u32)cg.sec[SEC_TEXT].used, z);
        ck(z[0] == 1 && z[1] == 2 && z[2] == 0 && z[3] == 0,
           "union: zeroing = largest-width immediate stores (8,4,4)");

        /* literal and assigned member values reach RAX (u32/u64 members) */
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x05\x00\x00\x00", 5) >= 0,
           "union: member value 5 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x0C\x00\x00\x00", 5) >= 0,
           "union: member value 12 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x15\x00\x00\x00", 5) >= 0,
           "union: member value 21 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x5A\x00\x00\x00", 5) >= 0,
           "union: member value 90 reaches RAX");

        /* member stores at offset 0 by member width: three u64 stores
           (literal g.w, g.w = 12, (*p).w = 21), one u32 store (w.d = 90),
           at least three u16 stores (v.b literal and assign, w.q = 3) */
        nst64 = count_op(text, (u32)cg.sec[SEC_TEXT].used, st64a, 4, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st64b, 3, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st64c, 4, NULL, 0);
        nst32 = count_op(text, (u32)cg.sec[SEC_TEXT].used, st32a, 3, ex4866, 2) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st32b, 2, ex4866, 2) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st32c, 3, ex4866, 2);
        nst16 = count_op(text, (u32)cg.sec[SEC_TEXT].used, st16a, 4, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st16b, 3, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st16c, 4, ex48, 1);
        ck(nst64 >= 3, "union: u64 member stores at offset 0");
        ck(nst32 == 1, "union: u32 member store at offset 0");
        ck(nst16 >= 3, "union: u16 member stores at offset 0");

        /* plain member reads at offset 0: w.d (u32) and v.b (u16), each once */
        nld32 = count_op(text, (u32)cg.sec[SEC_TEXT].used, ld32a, 3, ex4866, 2) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, ld32b, 2, ex4866, 2);
        nld16 = count_op(text, (u32)cg.sec[SEC_TEXT].used, ld16a, 5, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, ld16b, 4, NULL, 0);
        ck(nld32 == 1, "union: u32 member load at offset 0");
        ck(nld16 == 1, "union: u16 member load at offset 0");
        ck(count_op(text, (u32)cg.sec[SEC_TEXT].used, add32, 2, NULL, 0) == 1,
           "union: u32 sum in the return = add eax,ecx");

        /* the union reading of EX_FIELD is the struct field path with
           offset 0: no self-step leas of either base register */
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lerr_d8, 3) < 0 &&
           find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lerr_d32, 3) < 0 &&
           find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lers_d8, 3) < 0 &&
           find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lers_d32, 3) < 0,
           "union: member access adds no offset step (offset 0)");

        /* (*p).w loads the pointer value into the store-path base register */
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used, ldpr_d8, 4) >= 0 ||
           find_bytes(text, (u32)cg.sec[SEC_TEXT].used, ldpr_d32, 4) >= 0,
           "union: (*p).w loads the pointer first");

        if (t == 0) {
            ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "union: pe_write succeeds");
            if (msg) ck(0, msg);
            check_fixups(&cg, img, "union");
            {
                u32 ro_off = 0x200, data_off;
                SecId s;
                for (s = SEC_TEXT; s < SEC_RODATA; s++)
                    ro_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
                ck(img[ro_off] == 46 && img[ro_off + 8] == 1 &&
                   img[ro_off + 11] == 0 && img[ro_off + 12] == 0x2C &&
                   img[ro_off + 13] == 1,
                   "union: GB, GV, GW bytes in the serialized .rdata");
                data_off = ro_off + (((u32)cg.sec[SEC_RODATA].used + 0x1FFu) & ~0x1FFu);
                ck(img[data_off] == 51,
                   "union: GB2 bytes in the serialized .data");
            }
        }
    }
}

/* ---- UNION MIX: composite members, chains and array elements (T36).
   Struct members keep the struct field offsets inside the member (the
   chain g.s.y steps by 4), array-of-union elements stride by
   cg_union_size, and a size-12 union zeroes as 8 then 4 ---- */

static const char UNION_MIX_SRC[] =
    "struct S { x: u32, y: u32 }\n"
    "union Big { w: u64, s: S }\n"
    "union V { a: [3]u8, b: u16 }\n"
    "union T12 { a: [3]u32, b: u32 }\n"
    "fn main() -> i32 {\n"
    "    let mut g: Big = { s: { x: 1, y: 2 } };\n"
    "    let mut t: T12 = { a: [4, 5, 6] };\n"
    "    let mut vs: [2]V = [{ b: 3 }, { b: 4 }];\n"
    "    g.s.y = 5;\n"
    "    vs[1].b = 6;\n"
    "    let r2: u16 = vs[0].b;\n"
    "    return (g.s.x + r2 as u32) as i32;\n"
    "}\n"
    "let GS: Big = { s: { x: 7, y: 8 } };\n"
    "let GV2: V = { b: 300 };\n"
    "let mut GB3: Big = { w: 60 };\n";

static void test_union_mix(void)
{
    Codegen cg;
    const Program *p;
    Type *tu8 = NULL, *tu16 = NULL, *tu32 = NULL, *tu64 = NULL, *ti32 = NULL;
    Type *tv = NULL, *tvs = NULL;
    Decl *list[8];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 t;

    static const u8 ex4866[2] = { 0x48, 0x66 };
    static const u8 st32a[3] = { 0x89, 0x41, 0x00 };
    static const u8 st32b[2] = { 0x89, 0x01 };
    static const u8 st32c[3] = { 0x89, 0x44, 0x24 };
    static const u8 st16a[4] = { 0x66, 0x89, 0x41, 0x00 };
    static const u8 st16b[3] = { 0x66, 0x89, 0x01 };
    static const u8 st16c[4] = { 0x66, 0x89, 0x44, 0x24 };
    static const u8 ld32a[3] = { 0x8B, 0x40, 0x00 };
    static const u8 ld32b[2] = { 0x8B, 0x00 };
    static const u8 ld16a[5] = { 0x48, 0x0F, 0xB7, 0x40, 0x00 };
    static const u8 ld16b[4] = { 0x48, 0x0F, 0xB7, 0x00 };
    /* the one legitimate store-path step: struct field y at offset 4
       inside the member, and the [2]V element stride 4 */
    static const u8 lers4[4] = { 0x48, 0x8D, 0x49, 0x04 };
    static const u8 lerr_d8[3] = { 0x48, 0x8D, 0x40 };
    static const u8 lerr_d32[3] = { 0x48, 0x8D, 0x80 };
    static const u8 lers_d32[3] = { 0x48, 0x8D, 0x88 };
    static const u8 add32[2] = { 0x01, 0xC8 };

    reset_pool();
    t_src = (const u8 *)UNION_MIX_SRC;
    tu8 = ty_prim(PR_U8);
    tu16 = ty_prim(PR_U16);
    tu32 = ty_prim(PR_U32);
    tu64 = ty_prim(PR_U64);
    ti32 = ty_prim(PR_I32);

    {
        Field *sf = &fields[n_fields];
        fld("x: u32", 0, 1, tu32);
        fld("y: u32", 0, 1, tu32);
        list[0] = d_struct("struct S", 7, 1, sf, 2);
    }
    {
        Field *bf = &fields[n_fields];
        fld("w: u64", 0, 1, tu64);
        fld("s: S", 0, 1, ty_named("s: S", 3, 1));
        list[1] = d_union("union Big", 6, 3, bf, 2);
    }
    {
        Field *vf = &fields[n_fields];
        fld("a: [3]u8", 0, 1, ty_array(3, tu8));
        fld("b: u16", 0, 1, tu16);
        list[2] = d_union("union V", 6, 1, vf, 2);
    }
    /* union T12 { a: [3]u32, b: u32 }: largest member 12, align 4, size 12 */
    {
        Field *tf = &fields[n_fields];
        fld("a: [3]u32", 0, 1, ty_array(3, tu32));
        fld("b: u32", 0, 1, tu32);
        list[3] = d_union("union T12", 6, 3, tf, 2);
    }
    /* fn main: a nested struct member literal, an array member literal,
       an array of unions with per-element zero-then-store, the chain
       store g.s.y, the stride store vs[1].b, and flat member reads */
    {
        FieldInit *gi, *gsi, *ti, *vi0, *vi1;
        Expr *inner, *arr, *litg, *litt, *e0, *e1, *elems[2], *litvs;
        Stmt *l1, *l2, *l3, *s1, *s2, *lq, *lr;
        Stmt *lst[7];
        gsi = &finits[n_finits];
        finit("x: 1", 0, 1, e_int(1));
        finit("y: 2", 0, 1, e_int(2));
        inner = e_struct(gsi, 2);
        gi = &finits[n_finits];
        finit("s: {", 0, 1, inner);
        litg = e_struct(gi, 1);
        l1 = st_let("let mut g", 8, 1, ty_named("g: Big", 3, 3), litg, 1);
        ti = &finits[n_finits];
        {
            Expr *a4 = e_int(4), *a5 = e_int(5), *a6 = e_int(6);
            Expr *ael[3];
            ael[0] = a4; ael[1] = a5; ael[2] = a6;
            arr = e_array(ael, 3);
        }
        finit("a: [4", 0, 1, arr);
        litt = e_struct(ti, 1);
        l2 = st_let("let mut t", 8, 1, ty_named("t: T12", 3, 3), litt, 1);
        vi0 = &finits[n_finits];
        finit("b: 3", 0, 1, e_int(3));
        e0 = e_struct(vi0, 1);
        vi1 = &finits[n_finits];
        finit("b: 4", 0, 1, e_int(4));
        e1 = e_struct(vi1, 1);
        elems[0] = e0; elems[1] = e1;
        litvs = e_array(elems, 2);
        tv = ty_named("vs: [2]V", 7, 1);
        tvs = ty_array(2, tv);
        l3 = st_let("let mut vs", 8, 2, tvs, litvs, 1);
        s1 = st_assign(e_field(e_field(e_ident("g.s", 0, 1), "s: {", 0, 1),
                               "y: u32", 0, 1),
                       e_int(5));
        s2 = st_assign(e_field(e_index(e_ident("vs[1]", 0, 2), e_int(1)),
                               "b: u16", 0, 1),
                       e_int(6));
        lq = st_let("let r2", 4, 2, tu16,
                    e_field(e_index(e_ident("vs[0]", 0, 2), e_int(0)),
                            "b: u16", 0, 1), 0);
        lr = st_ret(e_cast(ti32,
                           e_bin(B_ADD,
                                 e_field(e_field(e_ident("g.s", 0, 1),
                                                 "s: {", 0, 1),
                                         "x: u32", 0, 1),
                                 e_cast(tu32, e_ident("r2", 0, 2)))));
        lst[0] = l1; lst[1] = l2; lst[2] = l3; lst[3] = s1; lst[4] = s2;
        lst[5] = lq; lst[6] = lr;
        list[4] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 7));
    }
    /* GS into .rodata, GV2 into .rodata, GB3 into .data */
    {
        FieldInit *gi, *gsi;
        Expr *inner;
        gsi = &finits[n_finits];
        finit("x: 7", 0, 1, e_int(7));
        finit("y: 8", 0, 1, e_int(8));
        inner = e_struct(gsi, 2);
        gi = &finits[n_finits];
        finit("s: { x: 7", 0, 1, inner);
        list[5] = d_let("GS", 0, 2, ty_named("GS: Big", 4, 3),
                        e_struct(gi, 1), 0);
    }
    {
        FieldInit *gi;
        gi = &finits[n_finits];
        finit("b: 300", 0, 1, e_int(300));
        list[6] = d_let("GV2", 0, 3, ty_named("GV2: V", 5, 1),
                        e_struct(gi, 1), 0);
    }
    {
        FieldInit *gi;
        gi = &finits[n_finits];
        finit("w: 60", 0, 1, e_int(60));
        list[7] = d_let("GB3", 0, 3, ty_named("GB3: Big", 5, 3),
                        e_struct(gi, 1), 1);
    }
    p = prog(list, 8);

    for (t = 0; t < 2; t++) {
        char tag[16];
        u32 z[4];
        int nst32, nst16, nld32, nld16;

        sprintf(tag, "umix %s", t ? "linux" : "uefi");
        codegen_init(&cg, p, t ? &target_linux : &target_uefi, t_src);
        if (codegen_run(&cg) != 0) {
            ck(0, "umix: codegen succeeds");
            fprintf(stderr, "  %s err: %s\n", tag,
                    cg.err_msg ? cg.err_msg : "?");
            return;
        }
        ck(cg.nlabels == 5, "umix: 5 labels (start, main, 3 globals)");
        ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
           cg.fixups[0].label == 1, "umix: only the stub call fixup");

        /* folded global images: GS = x@0, y@4 (size 8), GV2 = 2C 01 00 00 */
        ck(cg.sec[SEC_RODATA].used == 12, "umix: .rodata holds GS and GV2");
        ck(cg.sec[SEC_RODATA].base[0] == 7 && cg.sec[SEC_RODATA].base[4] == 8,
           "umix: GS nested struct member folded at field offsets");
        ck(cg.sec[SEC_RODATA].base[8] == 0x2C && cg.sec[SEC_RODATA].base[9] == 1 &&
           cg.sec[SEC_RODATA].base[10] == 0 && cg.sec[SEC_RODATA].base[11] == 0,
           "umix: GV2 = { b: 300 } at offset 0 with padding");
        ck(cg.sec[SEC_DATA].used == 8 && cg.sec[SEC_DATA].base[0] == 60 &&
           cg.sec[SEC_DATA].base[1] == 0, "umix: GB3 = { w: 60 } in .data");

        /* zero-then-store over composite shapes: g (8) one qword, t (12)
           qword then dword, the two [2]V elements one dword each — the
           largest-width-that-fits rule, no 2/1-byte remnants */
        text = cg.sec[SEC_TEXT].base;
        scan_zero_stores(text, (u32)cg.sec[SEC_TEXT].used, z);
        ck(z[0] == 2 && z[1] == 3 && z[2] == 0 && z[3] == 0,
           "umix: zeroing splits sizes 8 and 12 = 8+4, elements 4");

        /* literal values reach RAX (u32 member/array values) */
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x01\x00\x00\x00", 5) >= 0,
           "umix: nested member value 1 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x02\x00\x00\x00", 5) >= 0,
           "umix: nested member value 2 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x04\x00\x00\x00", 5) >= 0,
           "umix: array member value 4 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x05\x00\x00\x00", 5) >= 0,
           "umix: chain store value 5 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x06\x00\x00\x00", 5) >= 0,
           "umix: array member value 6 reaches RAX");

        /* u32 member stores: three T12 array elements plus g.s.y = 5;
           u16 member stores: two element literals plus vs[1].b = 6 */
        nst32 = count_op(text, (u32)cg.sec[SEC_TEXT].used, st32a, 3, ex4866, 2) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st32b, 2, ex4866, 2) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st32c, 3, ex4866, 2);
        nst16 = count_op(text, (u32)cg.sec[SEC_TEXT].used, st16a, 4, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st16b, 3, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st16c, 4, ex4866, 2);
        ck(nst32 >= 4, "umix: u32 member and element stores");
        ck(nst16 >= 3, "umix: u16 element member stores");

        /* reads at offset 0: g.s.x (u32) and vs[0].b (u16), each once */
        nld32 = count_op(text, (u32)cg.sec[SEC_TEXT].used, ld32a, 3, ex4866, 2) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, ld32b, 2, ex4866, 2);
        nld16 = count_op(text, (u32)cg.sec[SEC_TEXT].used, ld16a, 5, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, ld16b, 4, NULL, 0);
        ck(nld32 == 1, "umix: chain read g.s.x loads at offset 0");
        ck(nld16 == 1, "umix: element read vs[0].b loads at offset 0");
        ck(count_op(text, (u32)cg.sec[SEC_TEXT].used, add32, 2, NULL, 0) == 1,
           "umix: u32 sum in the return = add eax,ecx");

        /* the only store-path steps are the struct field offset 4 (g.s.y)
           and the element stride 4 (vs[1], element walking); the read
           path of this program adds no rax step at all */
        ck(count_op(text, (u32)cg.sec[SEC_TEXT].used, lers4, 4, NULL, 0) >= 2,
           "umix: chain and stride steps = lea rcx,[rcx+4]");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lerr_d8, 3) < 0 &&
           find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lerr_d32, 3) < 0 &&
           find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lers_d32, 3) < 0,
           "umix: no zero or spurious offset steps");

        if (t == 0) {
            ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "umix: pe_write succeeds");
            if (msg) ck(0, msg);
            check_fixups(&cg, img, "umix");
            {
                u32 ro_off = 0x200, data_off;
                SecId s;
                for (s = SEC_TEXT; s < SEC_RODATA; s++)
                    ro_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
                ck(img[ro_off] == 7 && img[ro_off + 4] == 8 &&
                   img[ro_off + 8] == 0x2C && img[ro_off + 9] == 1,
                   "umix: GS, GV2 bytes in the serialized .rdata");
                data_off = ro_off + (((u32)cg.sec[SEC_RODATA].used + 0x1FFu) & ~0x1FFu);
                ck(img[data_off] == 60,
                   "umix: GB3 bytes in the serialized .data");
            }
        }
    }
}

/* ---- UNION FACTS: cg_union_size / cg_union_align over the union formula
   (codegen.h union block, ast.md §7.1): alignment is the maximum member
   alignment, size is the largest member size rounded up to it ---- */

static const char UNION_FACTS_SRC[] =
    "union V { a: [3]u8, b: u16 }\n"
    "union W { d: u32, q: u16 }\n"
    "union P { p: *u8, b: u8 }\n"
    "struct S { x: u32, y: u32 }\n";

static void test_union_facts(void)
{
    Decl *dv, *dw, *dp, *ds;
    Field *fv, *fw, *fp, *fs;

    reset_pool();
    t_src = (const u8 *)UNION_FACTS_SRC;
    fv = &fields[n_fields];
    fld("a: [3]u8", 0, 1, ty_array(3, ty_prim(PR_U8)));
    fld("b: u16", 0, 1, ty_prim(PR_U16));
    dv = d_union("union V", 6, 1, fv, 2);
    fw = &fields[n_fields];
    fld("d: u32", 0, 1, ty_prim(PR_U32));
    fld("q: u16", 0, 1, ty_prim(PR_U16));
    dw = d_union("union W", 6, 1, fw, 2);
    fp = &fields[n_fields];
    fld("p: *u8", 0, 1, ty_ptr(ty_prim(PR_U8)));
    fld("b: u8", 0, 1, ty_prim(PR_U8));
    dp = d_union("union P", 6, 1, fp, 2);
    fs = &fields[n_fields];
    fld("x: u32", 0, 1, ty_prim(PR_U32));
    fld("y: u32", 0, 1, ty_prim(PR_U32));
    ds = d_struct("struct S", 7, 1, fs, 2);

    ck(cg_union_size(dv) == 4 && cg_union_align(dv) == 2,
       "ufacts: V = size 4, align 2 (ast.md §7.1 example)");
    ck(cg_union_size(dw) == 4 && cg_union_align(dw) == 4,
       "ufacts: W = size 4, align 4");
    ck(cg_union_size(dp) == 8 && cg_union_align(dp) == 8,
       "ufacts: P = size 8, align 8 (pointer member)");
    ck(cg_union_size(ds) == 0,
       "ufacts: non-union declaration reports 0");
}

/* ---- SIZE_OF: folded size_of(T) byte sizes on both targets (T43;
   syntax.md §8.8 with §4.6 struct and §4.7 union layout). A size_of form
   is one more constant leaf of the §8.6 L3 fold (§8.8 evaluation), so
   every let initializer below emits exactly one folded constant load of
   the established form mov eax,imm32; the scan walks the loads in
   statement order, so each operand class must fold to exactly its §8.8
   value ---- */

static const char SOF_SRC[] =
    "struct Pt { x: u32, y: u32 }\n"
    "struct Pad { a: u8, b: u32, c: u16 }\n"
    "struct In { v: u64 }\n"
    "struct Out { tag: u8, in: In, rows: [2]In, next: *Out }\n"
    "union V { a: [3]u8, b: u16 }\n"
    "union Cell { whole: u64, byte: u8, halves: [2]u32 }\n"
    "fn main() -> i32 {\n"
    "    let a: u64 = size_of(u8);\n"
    "    let b: u64 = size_of(i8);\n"
    "    let c: u64 = size_of(bool);\n"
    "    let d: u64 = size_of(i16);\n"
    "    let e: u64 = size_of(u32);\n"
    "    let f: u64 = size_of(i64);\n"
    "    let g: u64 = size_of(*u8);\n"
    "    let h: u64 = size_of(**u8);\n"
    "    let i: u64 = size_of(*Pt);\n"
    "    let j: u64 = size_of([4]u8);\n"
    "    let k: u64 = size_of([2][3]u8);\n"
    "    let l: u64 = size_of([10]Pt);\n"
    "    let m: u64 = size_of(Pad);\n"
    "    let n: u64 = size_of(Out);\n"
    "    let o: u64 = size_of(V);\n"
    "    let p: u64 = size_of(Cell);\n"
    "    let q: u64 = size_of(Pad) + size_of(V);\n"
    "    let r: u64 = size_of([2][3]u8) * 3;\n"
    "    let s: u32 = size_of(Out) as u32;\n"
    "    return 0;\n"
    "}\n";

static void test_size_of(void)
{
    Codegen cg;
    const Program *p;
    Type *tu8 = NULL, *ti8 = NULL, *tb = NULL, *ti16 = NULL, *tu16 = NULL;
    Type *tu32 = NULL, *ti64 = NULL, *tu64 = NULL, *ti32 = NULL;
    Type *tpt = NULL, *tpad = NULL, *tin = NULL, *tout = NULL;
    Type *tv = NULL, *tcell = NULL;
    Decl *list[7];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 t;

    /* expected folded value of every let, in statement order (§8.8 table
       and examples; Pad is the §4.6 struct, V and Cell the §4.7 unions,
       Out the nested composite with a struct field, an array field and a
       pointer field) */
    static const struct { const char *what; u32 v; } sof[19] = {
        { "size_of(u8)", 1 },
        { "size_of(i8)", 1 },
        { "size_of(bool)", 1 },
        { "size_of(i16)", 2 },
        { "size_of(u32)", 4 },
        { "size_of(i64)", 8 },
        { "size_of(*u8)", 8 },
        { "size_of(**u8)", 8 },
        { "size_of(*Pt)", 8 },
        { "size_of([4]u8)", 4 },
        { "size_of([2][3]u8)", 6 },
        { "size_of([10]Pt)", 80 },
        { "size_of(Pad)", 12 },
        { "size_of(Out)", 40 },
        { "size_of(V)", 4 },
        { "size_of(Cell)", 8 },
        { "size_of(Pad) + size_of(V)", 16 },
        { "size_of([2][3]u8) * 3", 18 },
        { "size_of(Out) as u32", 40 }
    };

    reset_pool();
    t_src = (const u8 *)SOF_SRC;
    tu8 = ty_prim(PR_U8);
    ti8 = ty_prim(PR_I8);
    tb = ty_prim(PR_BOOL);
    ti16 = ty_prim(PR_I16);
    tu16 = ty_prim(PR_U16);
    tu32 = ty_prim(PR_U32);
    ti64 = ty_prim(PR_I64);
    tu64 = ty_prim(PR_U64);
    ti32 = ty_prim(PR_I32);
    tpt = ty_named("Pt", 0, 2);
    tpad = ty_named("Pad", 0, 3);
    tin = ty_named("In", 0, 2);
    tout = ty_named("Out", 0, 3);
    tv = ty_named("V", 0, 1);
    tcell = ty_named("Cell", 0, 4);

    /* struct Pt { x: u32, y: u32 }: x@0, y@4, size 8 (stride of [10]Pt) */
    {
        Field *pf = &fields[n_fields];
        fld("x: u32", 0, 1, tu32);
        fld("y: u32", 0, 1, tu32);
        list[0] = d_struct("struct Pt", 7, 2, pf, 2);
    }
    /* struct Pad { a: u8, b: u32, c: u16 }: a@0, b@4, c@8, align 4, size 12
       (the §4.6 example, padding bytes 9-11 included) */
    {
        Field *df = &fields[n_fields];
        fld("a: u8", 0, 1, tu8);
        fld("b: u32", 0, 1, tu32);
        fld("c: u16", 0, 1, tu16);
        list[1] = d_struct("struct Pad", 7, 3, df, 3);
    }
    /* struct In { v: u64 }: size 8, align 8 */
    {
        Field *nf = &fields[n_fields];
        fld("v: u64", 0, 1, tu64);
        list[2] = d_struct("struct In", 7, 2, nf, 1);
    }
    /* struct Out { tag: u8, in: In, rows: [2]In, next: *Out }: tag@0,
       in@8, rows@16, next@32; align 8; size 40 (§8.8 Outer case) */
    {
        Field *of = &fields[n_fields];
        fld("tag: u8", 0, 3, tu8);
        fld("in: In", 0, 2, tin);
        fld("rows: [2]In", 0, 4, ty_array(2, tin));
        fld("next: *Out", 0, 4, ty_ptr(tout));
        list[3] = d_struct("struct Out", 7, 3, of, 4);
    }
    /* union V { a: [3]u8, b: u16 }: align 2, size 4, byte 3 padding
       (the §4.7 example) */
    {
        Field *vf = &fields[n_fields];
        fld("a: [3]u8", 0, 1, ty_array(3, tu8));
        fld("b: u16", 0, 1, tu16);
        list[4] = d_union("union V", 6, 1, vf, 2);
    }
    /* union Cell { whole: u64, byte: u8, halves: [2]u32 }: align 8, size 8 */
    {
        Field *cf = &fields[n_fields];
        fld("whole: u64", 0, 5, tu64);
        fld("byte: u8", 0, 4, tu8);
        fld("halves: [2]u32", 0, 6, ty_array(2, tu32));
        list[5] = d_union("union Cell", 6, 4, cf, 3);
    }
    /* fn main: one u64 (u32 for the cast) let per §8.8 case, then the
       three fold-leaf combinations, then return 0 */
    {
        Stmt *l[20], *r;
        l[0] = st_let("let a", 4, 1, tu64, e_size_of(tu8), 0);
        l[1] = st_let("let b", 4, 1, tu64, e_size_of(ti8), 0);
        l[2] = st_let("let c", 4, 1, tu64, e_size_of(tb), 0);
        l[3] = st_let("let d", 4, 1, tu64, e_size_of(ti16), 0);
        l[4] = st_let("let e", 4, 1, tu64, e_size_of(tu32), 0);
        l[5] = st_let("let f", 4, 1, tu64, e_size_of(ti64), 0);
        l[6] = st_let("let g", 4, 1, tu64, e_size_of(ty_ptr(tu8)), 0);
        l[7] = st_let("let h", 4, 1, tu64, e_size_of(ty_ptr(ty_ptr(tu8))), 0);
        l[8] = st_let("let i", 4, 1, tu64, e_size_of(ty_ptr(tpt)), 0);
        l[9] = st_let("let j", 4, 1, tu64, e_size_of(ty_array(4, tu8)), 0);
        l[10] = st_let("let k", 4, 1, tu64,
                       e_size_of(ty_array(2, ty_array(3, tu8))), 0);
        l[11] = st_let("let l", 4, 1, tu64, e_size_of(ty_array(10, tpt)), 0);
        l[12] = st_let("let m", 4, 1, tu64, e_size_of(tpad), 0);
        l[13] = st_let("let n", 4, 1, tu64, e_size_of(tout), 0);
        l[14] = st_let("let o", 4, 1, tu64, e_size_of(tv), 0);
        l[15] = st_let("let p", 4, 1, tu64, e_size_of(tcell), 0);
        l[16] = st_let("let q", 4, 1, tu64,
                       e_bin(B_ADD, e_size_of(tpad), e_size_of(tv)), 0);
        l[17] = st_let("let r", 4, 1, tu64,
                       e_bin(B_MUL, e_size_of(ty_array(2, ty_array(3, tu8))),
                             e_int(3)), 0);
        l[18] = st_let("let s", 4, 1, tu32, e_cast(tu32, e_size_of(tout)), 0);
        r = st_ret(e_int(0));
        l[19] = r;
        list[6] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(l, 20));
    }
    p = prog(list, 7);

    for (t = 0; t < 2; t++) {
        char tag[16];
        u32 k, pos;

        sprintf(tag, "sof %s", t ? "linux" : "uefi");
        codegen_init(&cg, p, t ? &target_linux : &target_uefi, t_src);
        if (codegen_run(&cg) != 0) {
            ck(0, "sof: codegen succeeds");
            fprintf(stderr, "  %s err: %s\n", tag,
                    cg.err_msg ? cg.err_msg : "?");
            return;
        }
        ck(cg.nlabels == 2, "sof: 2 labels (start, main)");
        ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
           cg.fixups[0].label == 1, "sof: only the stub call fixup");
        ck(cg.sec[SEC_RODATA].used == 0 && cg.sec[SEC_DATA].used == 0,
           "sof: no globals, empty .rodata/.data");

        /* each folded §8.8 value reaches RAX exactly once, in statement
           order: the scan resumes past every match, so a wrong or missing
           fold for any operand class breaks the sequence */
        text = cg.sec[SEC_TEXT].base;
        pos = 0;
        for (k = 0; k < 19; k++) {
            u8 pat[5];
            char name[96];
            int o;
            pat[0] = 0xB8;
            pat[1] = (u8)sof[k].v;
            pat[2] = 0;
            pat[3] = 0;
            pat[4] = 0;
            o = find_bytes(text + pos, (u32)cg.sec[SEC_TEXT].used - pos,
                           pat, 5);
            sprintf(name, "sof: %s = %u, folded and in order",
                    sof[k].what, sof[k].v);
            ck(o >= 0, name);
            if (o < 0) break;
            pos += (u32)o + 5;
        }

        if (t == 0) {
            ck(pe_write(&cg, &img, &imgsize, &msg) == 0,
               "sof: pe_write succeeds");
            if (msg) ck(0, msg);
            check_fixups(&cg, img, "sof");
        }
    }
}

int main(void)
{
    test_min();
    test_rich();
    test_fold();
    test_narrow();
    test_struct();
    test_nest();
    test_arr();
    test_union();
    test_union_mix();
    test_union_facts();
    test_size_of();
    return g_fail ? 1 : 0;
}
