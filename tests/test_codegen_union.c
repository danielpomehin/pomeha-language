/* test_codegen_union.c — host unit tests for stage 4 union emission
   (own main, no test framework). Hand-built ASTs from parser.h layouts;
   the tests link the backend only: union literals lower zero-then-store,
   every member sits at offset 0, mixed member stores overwrite the whole
   storage, and the union view's size/alignment facts flow into the byte
   patterns, on both targets. */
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



/* ---- hand-built AST: static node pools and small builders ---- */

#define POOL 512

static Expr  exprs[POOL];

  static u32 n_exprs;


static Stmt  stmts[POOL];

  static u32 n_stmts;


static Block blocks[POOL];

 static u32 n_blocks;

 static u32 n_params;


static Field fields[POOL];

 static u32 n_fields;


static FieldInit finits[POOL];

 static u32 n_finits;


static Decl  decls[POOL];

  static u32 n_decls;


static Type  types[POOL];

  static u32 n_types;



static const u8 *t_src;

                 /* current program source */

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



/* ---- UNION FACTS: cg_union_size / cg_union_align over the union formula
   (codegen.h union block, ast.md §7.1): alignment is the maximum member
   alignment, size is the largest member size rounded up to it ---- */

static const char UNION_FACTS_SRC[] =
    "union V { a: [3]u8, b: u16 }\n"
    "union W { d: u32, q: u16 }\n"
    "union P { p: *u8, b: u8 }\n"
    "struct S { x: u32, y: u32 }\n";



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

int main(void)
{
    test_union();
    test_union_mix();
    test_union_facts();
    return g_fail ? 1 : 0;
}
