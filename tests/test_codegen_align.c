/* test_codegen_align.c — host unit tests for the composite-alignment rule
   of docs/syntax.md §4.6/§4.7 (the T51 rule; byte-pattern coverage is this
   task, T57): a struct, a union or an array of them used as a field or
   member is placed at an offset that is a multiple of 8 even when the
   composite's own alignment is 1 or 2, primitives keep natural alignment,
   and the composite's own size and element stride are unchanged.

   Own main, same harness pattern as the stack-argument and union tests in
   tests/test_codegen.c: the AST is built by hand from the parser.h node
   layouts (plain structs, static pools), so the file links codegen.c plus
   the target files (pe.c, elf.c) and checks exactly what the backend
   emits, on both targets. The address-difference style of corpus
   a6_composite_align is mirrored at the byte level: the displacement a
   field-step lea adds to the base address is the field offset, so the
   asserted constant IS the address difference the corpus computes as
   (&o.i as u64) - (&o as u64). Assertions, per target:

   - the folded size_of constants of the corpus shapes (1/16/16/2/16/8/4/3,
     in statement order) and the frame-slot span of a 17-field Deep local;
   - literal member stores and field-step leas at offset 8 (Outer.i,
     WithU.u, Arr.r; Deep.t at 128 in disp32 form), offset 9 (Outer.b) and
     offset 0 (union members), with the natural-alignment offsets 1/2 and
     121 asserted absent;
   - the zero-then-store shapes of union members (largest width first,
     scanned like the T36 tests);
   - the folded .rodata/.data images of composite globals with their
     padding bytes, each global's label offset in its section, and the
     serialized image bytes (UEFI);
   - the emitted main body and section bytes byte-identical on both
     targets.

   Every check fails on a mismatch. */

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

static u64 rd64(const u8 *p)
{
    return rd32(p) | (u64)rd32(p + 4) << 32;
}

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
            site += (((u32)cg->sec[s].used + 0x1FFu) & ~0x1FFu);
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

/* ---- byte-pattern scans (same helpers as tests/test_codegen.c) ---- */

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

/* immediate-to-memory zero stores by width class z[0..3] = 8/4/2/1-byte
   (48 C7 / C7 / 66 C7 / C6, reg field 0, memory operand); the union
   zeroing pass is the only source of such stores in these programs */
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
                (mod == 0 && (m & 7) == 5)) { i++; continue; }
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
            i = pos + immlen;
        }
    }
}

/* ---- hand-built AST: static node pools and small builders (same as
   tests/test_codegen.c; only the node kinds these programs use) ---- */

#define POOL 512
static Expr  exprs[POOL];  static u32 n_exprs;
static Stmt  stmts[POOL];  static u32 n_stmts;
static Block blocks[POOL]; static u32 n_blocks;
static Field fields[POOL]; static u32 n_fields;
static FieldInit finits[POOL]; static u32 n_finits;
static Decl  decls[POOL];  static u32 n_decls;
static Type  types[POOL];  static u32 n_types;

static const u8 *t_src;                 /* current program source */

static u32 soff(const char *pat, u32 rel)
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

static Expr *e_field(Expr *base, const char *pat, u32 rel, u32 len)
{
    Expr *e = ex(EX_FIELD);
    e->u.fld.base = base;
    e->u.fld.name = sl(pat, rel, len);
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

static Stmt *st_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init,
                    int mut)
{
    Stmt *s = &stmts[n_stmts++];
    memset(s, 0, sizeof *s);
    s->kind = ST_LET;
    s->mut = (u8)mut;
    s->u.let.name = sl(pat, rel, len);
    s->u.let.ty = t;
    s->u.let.init = init;
    return s;
}

static Stmt *st_assign(Expr *target, Expr *value)
{
    Stmt *s = &stmts[n_stmts++];
    memset(s, 0, sizeof *s);
    s->kind = ST_ASSIGN;
    s->u.assign.target = target;
    s->u.assign.value = value;
    return s;
}

static Stmt *st_ret(Expr *v)
{
    Stmt *s = &stmts[n_stmts++];
    memset(s, 0, sizeof *s);
    s->kind = ST_RETURN;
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

static Decl *d_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init,
                   int mut)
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
    n_exprs = n_stmts = n_blocks = n_fields = n_finits = 0;
    n_decls = n_types = 0;
}

/* the seven corpus a6_composite_align declarations, shared by the local
   and the global test; the declaration prefix is byte-identical in
   ALIGN_SRC and GIMG_SRC, so the slice anchors resolve in both */
static u32 build_a6(Decl **list)
{
    Type *tu8 = ty_prim(PR_U8);
    Type *tu16 = ty_prim(PR_U16);
    Type *tinner = ty_named("Inner", 0, 5);
    Type *tu = ty_named("U", 0, 1);
    Field *inf, *ouf, *arf, *uf, *wuf, *wdf, *plf;

    /* struct Inner { x: u8 }: size 1, alignment 1 */
    inf = &fields[n_fields];
    fld("x: u8", 0, 1, tu8);
    list[0] = d_struct("struct Inner", 7, 5, inf, 1);
    /* struct Outer { a: u8, i: Inner, b: u8 }: a@0, i@8, b@9; align 8;
       size 16 (the T51 rule: the composite field i aligns to 8) */
    ouf = &fields[n_fields];
    fld("a: u8", 0, 1, tu8);
    fld("i: Inner", 0, 1, tinner);
    fld("b: u8", 0, 1, tu8);
    list[1] = d_struct("struct Outer", 7, 5, ouf, 3);
    /* struct Arr { a: u8, r: [2]Inner }: a@0, r@8 (2 bytes, stride 1);
       align 8; size 16 (array of composites aligns to 8 too) */
    arf = &fields[n_fields];
    fld("struct Arr { a", 13, 1, tu8);
    fld("r: [2]Inner", 0, 1, ty_array(2, tinner));
    list[2] = d_struct("struct Arr", 7, 3, arf, 2);
    /* union U { p: u8, q: u16 }: size 2, alignment 2 */
    uf = &fields[n_fields];
    fld("p: u8", 0, 1, tu8);
    fld("q: u16", 0, 1, tu16);
    list[3] = d_union("union U", 6, 1, uf, 2);
    /* struct WithU { a: u8, u: U }: a@0, u@8; align 8; size 16 (a union
       field aligns to 8 like any composite field) */
    wuf = &fields[n_fields];
    fld("struct WithU { a", 15, 1, tu8);
    fld("u: U", 0, 1, tu);
    list[4] = d_struct("struct WithU", 7, 5, wuf, 2);
    /* union Wide { i: Inner, b: u8 }: the composite member forces
       alignment 8; size 1 rounded up to 8 (the §4.7 member rule) */
    wdf = &fields[n_fields];
    fld("union Wide { i: Inner", 13, 1, tinner);
    fld("union Wide { i: Inner, b", 23, 1, tu8);
    list[5] = d_union("union Wide", 6, 4, wdf, 2);
    /* struct Plain { a: u8, b: u16 }: primitives keep natural alignment:
       b@2; size 4 (the negative control of the corpus) */
    plf = &fields[n_fields];
    fld("struct Plain { a", 15, 1, tu8);
    fld("b: u16", 0, 1, tu16);
    list[6] = d_struct("struct Plain", 7, 5, plf, 2);
    return 7;
}

/* ---- ALIGN: the corpus a6 shapes as locals, both targets. Frame slots
   (outbytes 0, locals in statement order): s1..s8 at 0..56, o at 64,
   w at 80, m at 96, ar at 104 — so the [rsp+disp] store constants ARE
   the field offsets 0/8/9 the corpus checks ---- */

static const char ALIGN_SRC[] =
    "struct Inner { x: u8 }\n"
    "struct Outer { a: u8, i: Inner, b: u8 }\n"
    "struct Arr { a: u8, r: [2]Inner }\n"
    "union U { p: u8, q: u16 }\n"
    "struct WithU { a: u8, u: U }\n"
    "union Wide { i: Inner, b: u8 }\n"
    "struct Plain { a: u8, b: u16 }\n"
    "fn main() -> i32 {\n"
    "    let s1: u64 = size_of(Inner);\n"
    "    let s2: u64 = size_of(Outer);\n"
    "    let s3: u64 = size_of(Arr);\n"
    "    let s4: u64 = size_of(U);\n"
    "    let s5: u64 = size_of(WithU);\n"
    "    let s6: u64 = size_of(Wide);\n"
    "    let s7: u64 = size_of(Plain);\n"
    "    let s8: u64 = size_of([3]Inner);\n"
    "    let mut o: Outer = { a: 1, i: { x: 2 }, b: 3 };\n"
    "    let mut w: WithU = { a: 1, u: { q: 513 } };\n"
    "    let mut m: Wide = { i: { x: 5 } };\n"
    "    let mut ar: Arr = { a: 7, r: [{ x: 8 }, { x: 9 }] };\n"
    "    o.i.x = 4;\n"
    "    m.b = 6;\n"
    "    return o.i.x as i32 + o.b as i32;\n"
    "}\n";

static void test_align_locals(void)
{
    Codegen cg;
    const Program *p;
    Type *tu64 = NULL, *ti32 = NULL;
    Decl *list[8];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 t;
    /* first-target capture for the both-target body comparison */
    static u8 body0[16384];
    u32 body0_len = 0;

    /* o.i.x = 4: value, base lea rcx,[rsp+64], field step 8, byte store */
    static const u8 seq_oix[17] = {
        0xB8, 0x04, 0x00, 0x00, 0x00,
        0x48, 0x8D, 0x4C, 0x24, 0x40,
        0x48, 0x8D, 0x49, 0x08,
        0x88, 0x41, 0x00
    };
    /* m.b = 6: value, base lea rcx,[rsp+96], byte store — the union
       member sits at offset 0, no field step between base and store */
    static const u8 seq_mb[13] = {
        0xB8, 0x06, 0x00, 0x00, 0x00,
        0x48, 0x8D, 0x4C, 0x24, 0x60,
        0x88, 0x41, 0x00
    };
    /* read o.i.x: lea rax,[rsp+64], field step 8, movzx rax,byte [rax] */
    static const u8 seq_rix[14] = {
        0x48, 0x8D, 0x44, 0x24, 0x40,
        0x48, 0x8D, 0x40, 0x08,
        0x48, 0x0F, 0xB6, 0x40, 0x00
    };
    /* read o.b: lea rax,[rsp+64], field step 9, movzx rax,byte [rax] */
    static const u8 seq_rib[14] = {
        0x48, 0x8D, 0x44, 0x24, 0x40,
        0x48, 0x8D, 0x40, 0x09,
        0x48, 0x0F, 0xB6, 0x40, 0x00
    };
    /* folded size of every let, in statement order (the corpus's eight
       size_of checks, docs/syntax.md §4.6/§4.7/§8.8) */
    static const struct { const char *what; u32 v; } sof[8] = {
        { "size_of(Inner)", 1 },
        { "size_of(Outer)", 16 },
        { "size_of(Arr)", 16 },
        { "size_of(U)", 2 },
        { "size_of(WithU)", 16 },
        { "size_of(Wide)", 8 },
        { "size_of(Plain)", 4 },
        { "size_of([3]Inner)", 3 }
    };
    /* byte-width member stores at [rsp+disp8]: 88 44 24 d */
    static const u8 b_rsp[3] = { 0x88, 0x44, 0x24 };
    /* qword slot stores at [rsp+disp8]: 48 89 44 24 d */
    static const u8 qw_rsp[4] = { 0x48, 0x89, 0x44, 0x24 };

    reset_pool();
    t_src = (const u8 *)ALIGN_SRC;
    tu64 = ty_prim(PR_U64);
    ti32 = ty_prim(PR_I32);
    build_a6(list);
    {
        Stmt *lst[15];
        FieldInit *xi, *oi, *ui, *wi, *mi, *di, *r0i, *r1i, *ai;
        Expr *inner, *olit, *ulit, *wlit, *mlit, *minner;
        Expr *r0, *r1, *rlit, *arlit;
        Expr *els[2];

        /* the corpus sizes as folded lets: one mov eax,imm32 per let */
        lst[0] = st_let("let s1", 4, 2, tu64, e_size_of(ty_named("Inner", 0, 5)), 0);
        lst[1] = st_let("let s2", 4, 2, tu64, e_size_of(ty_named("Outer", 0, 5)), 0);
        lst[2] = st_let("let s3", 4, 2, tu64, e_size_of(ty_named("Arr", 0, 3)), 0);
        lst[3] = st_let("let s4", 4, 2, tu64, e_size_of(ty_named("U", 0, 1)), 0);
        lst[4] = st_let("let s5", 4, 2, tu64, e_size_of(ty_named("WithU", 0, 5)), 0);
        lst[5] = st_let("let s6", 4, 2, tu64, e_size_of(ty_named("Wide", 0, 4)), 0);
        lst[6] = st_let("let s7", 4, 2, tu64, e_size_of(ty_named("Plain", 0, 5)), 0);
        lst[7] = st_let("let s8", 4, 2, tu64,
                        e_size_of(ty_array(3, ty_named("Inner", 0, 5))), 0);
        /* o: Outer = { a: 1, i: { x: 2 }, b: 3 } at slot 64 */
        xi = &finits[n_finits];
        finit("x: 2", 0, 1, e_int(2));
        inner = e_struct(xi, 1);
        oi = &finits[n_finits];
        finit("a: 1", 0, 1, e_int(1));
        finit("i: {", 0, 1, inner);
        finit("b: 3", 0, 1, e_int(3));
        olit = e_struct(oi, 3);
        lst[8] = st_let("let mut o", 8, 1, ty_named("o: Outer", 3, 5), olit, 1);
        /* w: WithU = { a: 1, u: { q: 513 } } at slot 80 (u at +8) */
        ui = &finits[n_finits];
        finit("q: 513", 0, 1, e_int(513));
        ulit = e_struct(ui, 1);
        wi = &finits[n_finits];
        finit("a: 1", 0, 1, e_int(1));
        finit("u: {", 0, 1, ulit);
        wlit = e_struct(wi, 2);
        lst[9] = st_let("let mut w", 8, 1, ty_named("w: WithU", 3, 5), wlit, 1);
        /* m: Wide = { i: { x: 5 } } at slot 96 (member at offset 0) */
        mi = &finits[n_finits];
        finit("x: 5", 0, 1, e_int(5));
        minner = e_struct(mi, 1);
        di = &finits[n_finits];
        finit("i: {", 0, 1, minner);
        mlit = e_struct(di, 1);
        lst[10] = st_let("let mut m", 8, 1, ty_named("m: Wide", 3, 4), mlit, 1);
        /* ar: Arr = { a: 7, r: [{ x: 8 }, { x: 9 }] } at slot 104
           (r at +8, elements at stride 1) */
        r0i = &finits[n_finits];
        finit("x: 8", 0, 1, e_int(8));
        r0 = e_struct(r0i, 1);
        r1i = &finits[n_finits];
        finit("x: 9", 0, 1, e_int(9));
        r1 = e_struct(r1i, 1);
        els[0] = r0;
        els[1] = r1;
        rlit = e_array(els, 2);
        ai = &finits[n_finits];
        finit("a: 7", 0, 1, e_int(7));
        finit("r: [{", 0, 1, rlit);
        arlit = e_struct(ai, 2);
        lst[11] = st_let("let mut ar", 8, 2, ty_named("ar: Arr", 4, 3), arlit, 1);
        /* address-difference writes (the corpus's &field - &base checks,
           emitted as the constant the field-step lea adds) */
        lst[12] = st_assign(e_field(e_field(e_ident("o", 0, 1),
                                            "i: Inner", 0, 1),
                                    "x: u8", 0, 1),
                            e_int(4));
        lst[13] = st_assign(e_field(e_ident("m", 0, 1), "b: u8", 0, 1),
                            e_int(6));
        /* the corpus's value reads: o.i.x and o.b */
        lst[14] = st_ret(e_bin(B_ADD,
                               e_cast(ti32,
                                      e_field(e_field(e_ident("o", 0, 1),
                                                      "i: Inner", 0, 1),
                                              "x: u8", 0, 1)),
                               e_cast(ti32,
                                      e_field(e_ident("o", 0, 1),
                                              "b: u8", 0, 1))));
        list[7] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 15));
    }
    p = prog(list, 8);

    for (t = 0; t < 2; t++) {
        char tag[16];
        u32 tused, z[4], k, pos;

        sprintf(tag, "align %s", t ? "linux" : "uefi");
        codegen_init(&cg, p, t ? &target_linux : &target_uefi, t_src);
        if (codegen_run(&cg) != 0) {
            ck(0, "align: codegen succeeds");
            fprintf(stderr, "  %s err: %s\n", tag,
                    cg.err_msg ? cg.err_msg : "?");
            return;
        }
        ck(cg.labels[0].defined == 1 && cg.labels[0].sec == SEC_TEXT &&
           cg.labels[0].off == 0, "align: _Start at text offset 0");
        ck(cg.labels[1].defined == 1 && cg.labels[1].sec == SEC_TEXT,
           "align: main defined in .text");
        ck(cg.nlabels == 2, "align: 2 labels (start, main)");
        ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
           cg.fixups[0].label == 1, "align: only the stub call fixup");
        ck(cg.sec[SEC_RODATA].used == 0 && cg.sec[SEC_DATA].used == 0,
           "align: no globals, empty .rodata/.data");

        text = cg.sec[SEC_TEXT].base;
        tused = (u32)cg.sec[SEC_TEXT].used;

        /* folded sizes in statement order: a wrong layout rule for any
           shape breaks the sequence (the corpus checks 1-8) */
        pos = 0;
        for (k = 0; k < 8; k++) {
            u8 pat[5];
            char name[96];
            int o;
            pat[0] = 0xB8;
            pat[1] = (u8)sof[k].v;
            pat[2] = 0;
            pat[3] = 0;
            pat[4] = 0;
            o = find_bytes(text + pos, tused - pos, pat, 5);
            sprintf(name, "align: %s = %u, folded and in order",
                    sof[k].what, sof[k].v);
            ck(o >= 0, name);
            if (o < 0) break;
            pos += (u32)o + 5;
        }

        /* o's literal member stores at slot 64 + the field offsets: the
           store displacement IS the field offset (a6: a@0, i@8, b@9) */
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x40", 4) >= 0,
           "align: o.a store at rsp+64 (slot base, offset 0)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x48", 4) >= 0,
           "align: o.i.x store at rsp+72 = slot+8 (composite field at 8)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x49", 4) >= 0,
           "align: o.b store at rsp+73 = slot+9");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x41", 4) < 0 &&
           find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x42", 4) < 0,
           "align: no stores at the natural-alignment offsets 1/2");

        /* w's union field u at slot 80 + 8: the size-2 union is zeroed
           there with one 2-byte immediate store and the member value is
           stored at the same address (member offset 0) */
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x50", 4) >= 0,
           "align: w.a store at rsp+80 (slot base, offset 0)");
        ck(find_bytes(text, tused,
                      (const u8 *)"\x66\xC7\x44\x24\x58\x00\x00", 7) >= 0,
           "align: w.u zeroed at rsp+88 = slot+8 (union field at 8)");
        ck(find_bytes(text, tused, (const u8 *)"\x66\x89\x44\x24\x58", 5) >= 0,
           "align: w.u.q store at rsp+88 (member offset 0)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x51", 4) < 0,
           "align: no WithU field store at offset 1");
        ck(find_bytes(text, tused,
                      (const u8 *)"\xB8\x01\x02\x00\x00", 5) >= 0,
           "align: w.u.q value 513 reaches RAX");

        /* m: union Wide at slot 96 — zeroed with one 8-byte store, the
           composite member written in place at offset 0 */
        ck(find_bytes(text, tused,
                      (const u8 *)"\x48\xC7\x44\x24\x60\x00\x00\x00\x00",
                      9) >= 0,
           "align: m zeroed at rsp+96 with one 8-byte store (Wide size 8)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x60", 4) >= 0,
           "align: m.i.x store at rsp+96 (member offset 0)");

        /* ar: r at slot 104 + 8, elements at stride 1 (the composite's
           own size): 112 and 113 */
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x68", 4) >= 0,
           "align: ar.a store at rsp+104 (slot base, offset 0)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x70", 4) >= 0,
           "align: ar.r[0].x store at rsp+112 = slot+8 (array field at 8)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x71", 4) >= 0,
           "align: ar.r[1].x store at rsp+113 (element stride 1)");

        /* aggregate store shapes: 8 byte-width member stores (o 3, w 1,
           m 1, ar 3); qword [rsp+d8] stores: the 8 fold-let slots plus
           the one disp8 temp store of the return sum's result slot
           (TMP_OFF(0) = 120), every other temp store sits at 128+ and
           takes the disp32 form excluded by this pattern */
        ck(count_op(text, tused, b_rsp, 3, NULL, 0) == 8,
           "align: 8 byte member stores at [rsp+d8]");
        ck(count_op(text, tused, qw_rsp, 4, NULL, 0) == 9,
           "align: 9 qword disp8 stores (8 fold slots + 1 temp at 120)");

        /* the emitted address differences: value, base, constant step */
        ck(find_bytes(text, tused, seq_oix, 17) >= 0,
           "align: o.i.x = 4 = value, base lea, field step 8, byte store");
        ck(find_bytes(text, tused, seq_mb, 13) >= 0,
           "align: m.b = 6 = value, base lea, store (member offset 0)");
        ck(find_bytes(text, tused, seq_rix, 14) >= 0,
           "align: o.i.x read = base lea, field step 8, movzx");
        ck(find_bytes(text, tused, seq_rib, 14) >= 0,
           "align: o.b read = base lea, field step 9, movzx");
        ck(find_bytes(text, tused, (const u8 *)"\x48\x8D\x49\x01", 4) < 0,
           "align: no field step of 1 on the store path");

        /* union zeroing shapes: Wide once at 8 bytes, U once at 2 */
        scan_zero_stores(text, tused, z);
        ck(z[0] == 1 && z[1] == 0 && z[2] == 1 && z[3] == 0,
           "align: union zeroing = one 8-byte and one 2-byte store");

        if (t == 0) {
            ck(pe_write(&cg, &img, &imgsize, &msg) == 0,
               "align: pe_write succeeds");
            if (msg) ck(0, msg);
            check_fixups(&cg, img, "align");
            body0_len = tused - cg.labels[1].off;
            memcpy(body0, text + cg.labels[1].off, body0_len);
        } else {
            ck(tused - cg.labels[1].off == body0_len &&
               memcmp(text + cg.labels[1].off, body0, body0_len) == 0,
               "align: main body byte-identical on both targets");
        }
    }
}

/* ---- DEEP: a composite field past the disp8 range must land exactly at
   128 (15 u64 fields at 0..119, the u8 g at 120), forcing the disp32
   forms; the natural-alignment offset 121 would emit disp8 encodings
   instead, and its size would round to 128, not 136 ---- */

static const char DEEP_SRC[] =
    "struct Inner { x: u8 }\n"
    "struct Deep { f0: u64, f1: u64, f2: u64, f3: u64, f4: u64, f5: u64, f6: u64, f7: u64,\n"
    "              f8: u64, f9: u64, f10: u64, f11: u64, f12: u64, f13: u64, f14: u64, g: u8,\n"
    "              t: Inner }\n"
    "fn main() -> i32 {\n"
    "    let mut d: Deep = { f0: 0, f1: 1, f2: 2, f3: 3, f4: 4, f5: 5, f6: 6, f7: 7,\n"
    "                        f8: 8, f9: 9, f10: 10, f11: 11, f12: 12, f13: 13, f14: 14, g: 15,\n"
    "                        t: { x: 9 } };\n"
    "    let s: u64 = size_of(Deep);\n"
    "    d.t.x = 7;\n"
    "    return d.t.x as i32;\n"
    "}\n";

static void test_align_deep(void)
{
    Codegen cg;
    const Program *p;
    Type *tu64 = NULL, *ti32 = NULL, *tinner = NULL, *tdeep = NULL;
    Decl *list[3];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 t;
    static u8 body0[16384];
    u32 body0_len = 0;

    /* d.t.x = 7: value, lea rcx,[rsp+0], field step 128 as disp32, store */
    static const u8 seq_dtx[20] = {
        0xB8, 0x07, 0x00, 0x00, 0x00,
        0x48, 0x8D, 0x4C, 0x24, 0x00,
        0x48, 0x8D, 0x89, 0x80, 0x00, 0x00, 0x00,
        0x88, 0x41, 0x00
    };
    /* read d.t.x: lea rax,[rsp+0], field step 128 as disp32, movzx */
    static const u8 seq_rdx[17] = {
        0x48, 0x8D, 0x44, 0x24, 0x00,
        0x48, 0x8D, 0x80, 0x80, 0x00, 0x00, 0x00,
        0x48, 0x0F, 0xB6, 0x40, 0x00
    };
    static const u8 b_rsp[3] = { 0x88, 0x44, 0x24 };
    static const u8 qw_rsp[4] = { 0x48, 0x89, 0x44, 0x24 };

    reset_pool();
    t_src = (const u8 *)DEEP_SRC;
    tu64 = ty_prim(PR_U64);
    ti32 = ty_prim(PR_I32);
    tinner = ty_named("Inner", 0, 5);
    tdeep = ty_named("Deep", 0, 4);
    {
        Stmt *lst[4];
        Field *inf, *df;
        FieldInit *di, *ti;
        Expr *inner, *dlit;
        char pat[16];
        u32 k;

        /* struct Inner { x: u8 }: the member type's own row (every decl
           of the source must be present in the hand-built AST) */
        inf = &fields[n_fields];
        fld("x: u8", 0, 1, ty_prim(PR_U8));
        list[0] = d_struct("struct Inner", 7, 5, inf, 1);
        df = &fields[n_fields];
        for (k = 0; k < 15; k++) {
            sprintf(pat, "f%d: u64", k);
            fld(pat, 0, k < 10 ? 2 : 3, tu64);
        }
        /* the narrow g before the composite member makes the natural
           offset 121 differ from the rule's 128 */
        fld("g: u8", 0, 1, ty_prim(PR_U8));
        fld("t: Inner", 0, 1, tinner);
        list[1] = d_struct("struct Deep", 7, 4, df, 17);
        /* d: Deep = { f0..f14, g: 15, t: { x: 9 } } at slot 0 */
        ti = &finits[n_finits];
        finit("x: 9", 0, 1, e_int(9));
        inner = e_struct(ti, 1);
        di = &finits[n_finits];
        for (k = 0; k < 15; k++) {
            Expr *ev = e_int(k);
            sprintf(pat, "f%d: %d", k, k);
            finit(pat, 0, k < 10 ? 2 : 3, ev);
        }
        finit("g: 15", 0, 1, e_int(15));
        finit("t: { x", 0, 1, inner);
        dlit = e_struct(di, 17);
        lst[0] = st_let("let mut d", 8, 1, ty_named("d: Deep", 3, 4), dlit, 1);
        lst[1] = st_let("let s", 4, 1, tu64, e_size_of(tdeep), 0);
        lst[2] = st_assign(e_field(e_field(e_ident("d", 0, 1),
                                           "t: Inner", 0, 1),
                                   "x: u8", 0, 1),
                           e_int(7));
        lst[3] = st_ret(e_cast(ti32,
                               e_field(e_field(e_ident("d", 0, 1),
                                               "t: Inner", 0, 1),
                                       "x: u8", 0, 1)));
        list[2] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 4));
    }
    p = prog(list, 3);

    for (t = 0; t < 2; t++) {
        char tag[16];
        u32 tused;

        sprintf(tag, "deep %s", t ? "linux" : "uefi");
        codegen_init(&cg, p, t ? &target_linux : &target_uefi, t_src);
        if (codegen_run(&cg) != 0) {
            ck(0, "deep: codegen succeeds");
            fprintf(stderr, "  %s err: %s\n", tag,
                    cg.err_msg ? cg.err_msg : "?");
            return;
        }
        ck(cg.nlabels == 2, "deep: 2 labels (start, main)");
        ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
           cg.fixups[0].label == 1, "deep: only the stub call fixup");
        ck(cg.sec[SEC_RODATA].used == 0 && cg.sec[SEC_DATA].used == 0,
           "deep: no globals, empty .rodata/.data");

        text = cg.sec[SEC_TEXT].base;
        tused = (u32)cg.sec[SEC_TEXT].used;

        /* size_of(Deep) = 136: 15 u64 fields to 120, the u8 g at 120,
           the composite member t at 128 (aligned to 8 past 121), size
           rounded to 136 */
        ck(find_bytes(text, tused, (const u8 *)"\xB8\x88\x00\x00\x00", 5) >= 0,
           "deep: size_of(Deep) folds to 136");

        /* the 15 qword field stores walk 0..112 at stride 8 */
        ck(count_op(text, tused, qw_rsp, 4, NULL, 0) == 15,
           "deep: 15 qword field stores at [rsp+d8]");

        /* the composite member t lands at exactly 128: its byte store is
           the disp32 SIB form; the natural-alignment offset 121 (and the
           disp8 forms it would produce) must not appear; the one legal
           disp8 byte store is the u8 field g at 120 */
        ck(find_bytes(text, tused,
                      (const u8 *)"\x88\x84\x24\x80\x00\x00\x00", 7) >= 0,
           "deep: t.x literal store at rsp+128 (disp32 form)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x78", 4) >= 0,
           "deep: g store at rsp+120 (u8 field, natural alignment)");
        ck(count_op(text, tused, b_rsp, 3, NULL, 0) == 1,
           "deep: exactly one disp8 byte store (g at 120)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x79", 4) < 0,
           "deep: no store at the natural-alignment offset 121");

        /* the s let at slot 136 pins the Deep slot span: 136 bytes */
        ck(find_bytes(text, tused,
                      (const u8 *)"\x48\x89\x84\x24\x88\x00\x00\x00", 8) >= 0,
           "deep: s slot store at rsp+136 (Deep spans 136 bytes)");

        /* the emitted address difference to d.t.x is the constant 128 in
           both directions (a6 style, past disp8 range) */
        ck(find_bytes(text, tused, seq_dtx, 20) >= 0,
           "deep: d.t.x = 7 = value, base lea, field step 128, store");
        ck(find_bytes(text, tused, seq_rdx, 17) >= 0,
           "deep: d.t.x read = base lea, field step 128, movzx");
        ck(find_bytes(text, tused, (const u8 *)"\x48\x8D\x49\x79", 4) < 0 &&
           find_bytes(text, tused, (const u8 *)"\x48\x8D\x40\x79", 4) < 0,
           "deep: no field step of 121 on either path");

        if (t == 0) {
            ck(pe_write(&cg, &img, &imgsize, &msg) == 0,
               "deep: pe_write succeeds");
            if (msg) ck(0, msg);
            check_fixups(&cg, img, "deep");
            body0_len = tused - cg.labels[1].off;
            memcpy(body0, text + cg.labels[1].off, body0_len);
        } else {
            ck(tused - cg.labels[1].off == body0_len &&
               memcmp(text + cg.labels[1].off, body0, body0_len) == 0,
               "deep: main body byte-identical on both targets");
        }
    }
}

/* ---- GIMG: the folded .rodata/.data images of composite globals carry
   the aligned offsets and the padding bytes; each global starts at its
   own alignment in section order, so the label offsets pin the sizes
   (16/16/16/8/4), and Plain shows primitives at natural alignment ---- */

static const char GIMG_SRC[] =
    "struct Inner { x: u8 }\n"
    "struct Outer { a: u8, i: Inner, b: u8 }\n"
    "struct Arr { a: u8, r: [2]Inner }\n"
    "union U { p: u8, q: u16 }\n"
    "struct WithU { a: u8, u: U }\n"
    "union Wide { i: Inner, b: u8 }\n"
    "struct Plain { a: u8, b: u16 }\n"
    "fn main() -> i32 {\n"
    "    return 0;\n"
    "}\n"
    "let O: Outer = { a: 1, i: { x: 2 }, b: 3 };\n"
    "let A2: Arr = { a: 4, r: [{ x: 5 }, { x: 6 }] };\n"
    "let WU: WithU = { a: 7, u: { q: 513 } };\n"
    "let W8: Wide = { i: { x: 21 } };\n"
    "let PL: Plain = { a: 8, b: 9 };\n"
    "let mut G: Outer = { a: 11, i: { x: 12 }, b: 13 };\n"
    "let mut GU: WithU = { a: 14, u: { q: 300 } };\n";

static void test_align_globals(void)
{
    Codegen cg;
    const Program *p;
    Type *ti32 = NULL;
    Decl *list[15];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    u32 t;
    static u8 ro0[4096], da0[4096], tx0[16384];
    u32 ro0_len = 0, da0_len = 0, tx0_off = 0, tx0_len = 0;

    reset_pool();
    t_src = (const u8 *)GIMG_SRC;
    ti32 = ty_prim(PR_I32);
    build_a6(list);
    list[7] = d_fn("fn main", 3, 4, ti32, NULL, 0, NULL);
    {
        Stmt *r0 = st_ret(e_int(0));
        list[7]->u.fn.body = blk(&r0, 1);
    }
    /* globals in source order: labels 2..8; immutable into .rodata,
       mutable into .data */
    {
        FieldInit *oi, *ii;
        Expr *inner, *lit;
        ii = &finits[n_finits];
        finit("x: 2", 0, 1, e_int(2));
        inner = e_struct(ii, 1);
        oi = &finits[n_finits];
        finit("a: 1", 0, 1, e_int(1));
        finit("i: {", 0, 1, inner);
        finit("b: 3", 0, 1, e_int(3));
        lit = e_struct(oi, 3);
        list[8] = d_let("O: Outer", 0, 1, ty_named("O: Outer", 3, 5), lit, 0);
    }
    {
        FieldInit *ai, *e0i, *e1i;
        Expr *e0, *e1, *els[2], *rlit, *lit;
        e0i = &finits[n_finits];
        finit("x: 5", 0, 1, e_int(5));
        e0 = e_struct(e0i, 1);
        e1i = &finits[n_finits];
        finit("x: 6", 0, 1, e_int(6));
        e1 = e_struct(e1i, 1);
        els[0] = e0;
        els[1] = e1;
        rlit = e_array(els, 2);
        ai = &finits[n_finits];
        finit("a: 4", 0, 1, e_int(4));
        finit("r: [{", 0, 1, rlit);
        lit = e_struct(ai, 2);
        list[9] = d_let("A2: Arr", 0, 2, ty_named("A2: Arr", 4, 3), lit, 0);
    }
    {
        FieldInit *ui, *wi;
        Expr *ulit, *lit;
        ui = &finits[n_finits];
        finit("q: 513", 0, 1, e_int(513));
        ulit = e_struct(ui, 1);
        wi = &finits[n_finits];
        finit("a: 7", 0, 1, e_int(7));
        finit("u: {", 0, 1, ulit);
        lit = e_struct(wi, 2);
        list[10] = d_let("WU: WithU", 0, 2, ty_named("WU: WithU", 4, 5), lit, 0);
    }
    {
        FieldInit *mi, *di;
        Expr *minner, *lit;
        mi = &finits[n_finits];
        finit("x: 21", 0, 1, e_int(21));
        minner = e_struct(mi, 1);
        di = &finits[n_finits];
        finit("i: {", 0, 1, minner);
        lit = e_struct(di, 1);
        list[11] = d_let("W8: Wide", 0, 2, ty_named("W8: Wide", 4, 4), lit, 0);
    }
    {
        FieldInit *pi;
        Expr *lit;
        pi = &finits[n_finits];
        finit("a: 8", 0, 1, e_int(8));
        finit("b: 9", 0, 1, e_int(9));
        lit = e_struct(pi, 2);
        list[12] = d_let("PL: Plain", 0, 2, ty_named("PL: Plain", 4, 5), lit, 0);
    }
    {
        FieldInit *oi, *ii;
        Expr *inner, *lit;
        ii = &finits[n_finits];
        finit("x: 12", 0, 1, e_int(12));
        inner = e_struct(ii, 1);
        oi = &finits[n_finits];
        finit("a: 11", 0, 1, e_int(11));
        finit("i: {", 0, 1, inner);
        finit("b: 13", 0, 1, e_int(13));
        lit = e_struct(oi, 3);
        list[13] = d_let("G: Outer", 0, 1, ty_named("G: Outer", 3, 5), lit, 1);
    }
    {
        FieldInit *ui, *wi;
        Expr *ulit, *lit;
        ui = &finits[n_finits];
        finit("q: 300", 0, 1, e_int(300));
        ulit = e_struct(ui, 1);
        wi = &finits[n_finits];
        finit("a: 14", 0, 1, e_int(14));
        finit("u: {", 0, 1, ulit);
        lit = e_struct(wi, 2);
        list[14] = d_let("GU: WithU", 0, 2, ty_named("GU: WithU", 4, 5), lit, 1);
    }
    p = prog(list, 15);

    for (t = 0; t < 2; t++) {
        char tag[16];
        const u8 *ro, *da;

        sprintf(tag, "gimg %s", t ? "linux" : "uefi");
        codegen_init(&cg, p, t ? &target_linux : &target_uefi, t_src);
        if (codegen_run(&cg) != 0) {
            ck(0, "gimg: codegen succeeds");
            fprintf(stderr, "  %s err: %s\n", tag,
                    cg.err_msg ? cg.err_msg : "?");
            return;
        }
        ck(cg.nlabels == 9,
           "gimg: 9 labels (_Start, main, 7 globals)");
        ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
           cg.fixups[0].label == 1, "gimg: only the stub call fixup");
        ck(cg.sec[SEC_RODATA].used == 60,
           "gimg: .rodata holds O, A2, WU, W8, PL (60 bytes)");
        ck(cg.sec[SEC_DATA].used == 32,
           "gimg: .data holds G, GU (32 bytes)");

        /* each global starts at its alignment in section order, so the
           label offsets pin every composite size: 16/16/16/8/4 */
        ck(cg.labels[2].sec == SEC_RODATA && cg.labels[2].off == 0,
           "gimg: O at .rodata 0");
        ck(cg.labels[3].sec == SEC_RODATA && cg.labels[3].off == 16,
           "gimg: A2 at .rodata 16 (Outer size 16)");
        ck(cg.labels[4].sec == SEC_RODATA && cg.labels[4].off == 32,
           "gimg: WU at .rodata 32 (Arr size 16)");
        ck(cg.labels[5].sec == SEC_RODATA && cg.labels[5].off == 48,
           "gimg: W8 at .rodata 48 (WithU size 16)");
        ck(cg.labels[6].sec == SEC_RODATA && cg.labels[6].off == 56,
           "gimg: PL at .rodata 56 (Wide size 8)");
        ck(cg.labels[7].sec == SEC_DATA && cg.labels[7].off == 0,
           "gimg: G at .data 0");
        ck(cg.labels[8].sec == SEC_DATA && cg.labels[8].off == 16,
           "gimg: GU at .data 16 (Outer size 16)");

        ro = cg.sec[SEC_RODATA].base;
        da = cg.sec[SEC_DATA].base;
        ck(ro[0] == 1 && ro[8] == 2 && ro[9] == 3 && ro[15] == 0,
           "gimg: O = a@0, i@8, b@9, padding bytes present to 16");
        ck(ro[16] == 4 && ro[24] == 5 && ro[25] == 6 && ro[31] == 0,
           "gimg: A2 = a@0, r@8 with element stride 1, padding to 16");
        ck(ro[32] == 7 && ro[40] == 1 && ro[41] == 2 && ro[47] == 0,
           "gimg: WU = a@0, u@8 (q bytes 01 02), padding to 16");
        ck(ro[48] == 21 && ro[49] == 0 && ro[55] == 0,
           "gimg: W8 = member bytes at offset 0, union size 8 padding");
        ck(ro[56] == 8 && ro[57] == 0 && ro[58] == 9 && ro[59] == 0,
           "gimg: PL = a@0, b@2 natural alignment, size 4");
        ck(da[0] == 11 && da[8] == 12 && da[9] == 13 && da[15] == 0,
           "gimg: G = a@0, i@8, b@9 in .data");
        ck(da[16] == 14 && da[24] == 0x2C && da[25] == 1 && da[31] == 0,
           "gimg: GU = a@0, u@8, q = 300 little-endian, padding to 16");

        if (t == 0) {
            u32 ro_off = 0x200, data_off;
            SecId s;
            ck(pe_write(&cg, &img, &imgsize, &msg) == 0,
               "gimg: pe_write succeeds");
            if (msg) ck(0, msg);
            check_fixups(&cg, img, "gimg");
            for (s = SEC_TEXT; s < SEC_RODATA; s++)
                ro_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
            ck(img[ro_off] == 1 && img[ro_off + 8] == 2 &&
               img[ro_off + 9] == 3, "gimg: O bytes in the serialized .rdata");
            ck(img[ro_off + 48] == 21 && img[ro_off + 56] == 8 &&
               img[ro_off + 58] == 9,
               "gimg: W8 and PL bytes in the serialized .rdata");
            data_off = ro_off +
                       (((u32)cg.sec[SEC_RODATA].used + 0x1FFu) & ~0x1FFu);
            ck(img[data_off] == 11 && img[data_off + 8] == 12 &&
               img[data_off + 9] == 13,
               "gimg: G bytes in the serialized .data");
            ck(img[data_off + 24] == 0x2C && img[data_off + 25] == 1,
               "gimg: GU bytes in the serialized .data");
            ro0_len = (u32)cg.sec[SEC_RODATA].used;
            da0_len = (u32)cg.sec[SEC_DATA].used;
            tx0_off = cg.labels[1].off;
            tx0_len = (u32)cg.sec[SEC_TEXT].used - tx0_off;
            memcpy(ro0, ro, ro0_len);
            memcpy(da0, da, da0_len);
            memcpy(tx0, cg.sec[SEC_TEXT].base + tx0_off, tx0_len);
        } else {
            ck((u32)cg.sec[SEC_RODATA].used == ro0_len &&
               memcmp(cg.sec[SEC_RODATA].base, ro0, ro0_len) == 0 &&
               (u32)cg.sec[SEC_DATA].used == da0_len &&
               memcmp(cg.sec[SEC_DATA].base, da0, da0_len) == 0 &&
               (u32)cg.sec[SEC_TEXT].used - cg.labels[1].off == tx0_len &&
               memcmp(cg.sec[SEC_TEXT].base + cg.labels[1].off, tx0,
                      tx0_len) == 0,
               "gimg: sections and main body byte-identical on both targets");
        }
    }
}

int main(void)
{
    test_align_locals();
    test_align_deep();
    test_align_globals();
    return g_fail ? 1 : 0;
}
