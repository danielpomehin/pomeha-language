/* test_codegen_sizeof.c — host unit tests for folded size_of emission
   (own main, no test framework). Hand-built ASTs from parser.h layouts;
   the tests link the backend only and check that every size_of form folds
   to the u64 byte constant of its type through the derived type views, on
   both targets (docs/syntax.md §8.8, docs/backend.md). */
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
    test_size_of();
    return g_fail ? 1 : 0;
}
