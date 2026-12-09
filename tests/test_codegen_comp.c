/* test_codegen_comp.c — host unit tests for stage 4 composite emission
   (own main, no test framework). Hand-built ASTs from parser.h layouts;
   the tests link the backend only and check exactly what it consumes:
   struct/array literal byte patterns, nested composites, member-by-member
   stores into the binding's own bytes, on both targets. */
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

int main(void)
{
    test_struct();
    test_nest();
    test_arr();
    return g_fail ? 1 : 0;
}
