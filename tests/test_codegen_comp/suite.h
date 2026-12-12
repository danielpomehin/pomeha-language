/* test_codegen_comp.c — host unit tests for stage 4 composite emission
   (own main, no test framework). Hand-built ASTs from parser.h layouts;
   the tests link the backend only and check exactly what it consumes:
   struct/array literal byte patterns, nested composites, member-by-member
   stores into the binding's own bytes, on both targets. */

#ifndef POMEHA_TEST_CODEGEN_COMP_SUITE_H
#define POMEHA_TEST_CODEGEN_COMP_SUITE_H

#include <stdio.h>

#include <string.h>

#include "../../src/codegen.h"

/* ---- hand-built AST: static node pools and small builders ---- */
#define POOL 512

void ck(int ok, const char *name);

u32 rd32(const u8 *p);

u64 rd64(const u8 *p);

u32 soff(const char *pat, u32 rel)   /* name slice from the source */;

Slice sl(const char *pat, u32 rel, u32 len);

Type *test_codegen_comp_ty_prim(int prim);

Type *test_codegen_comp_ty_ptr(Type *inner);

Type *ty_array(u64 len, Type *elem);

Type *ty_named(const char *pat, u32 rel, u32 len);

Expr *ex(int kind);

Expr *e_int(u64 v);

Expr *e_ident(const char *pat, u32 rel, u32 len);

Expr *e_bin(int op, Expr *l, Expr *r);

Expr *e_un(int op, Expr *x);

Expr *e_index(Expr *b, Expr *i);

Expr *e_array(Expr **elems, u32 n);

FieldInit *finit(const char *pat, u32 rel, u32 len, Expr *val);

Expr *e_struct(FieldInit *list, u32 n);

Expr *e_field(Expr *base, const char *pat, u32 rel, u32 len);

Field *fld(const char *pat, u32 rel, u32 len, Type *t);

Decl *d_struct(const char *pat, u32 rel, u32 len, Field *flist, u32 nf);

Stmt *st(int kind);

Stmt *st_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init, int mut);

Stmt *st_assign(Expr *target, Expr *value);

Stmt *st_ret(Expr *v);

Block *blk(Stmt **list, u32 n);

Decl *d_fn(const char *pat, u32 rel, u32 len, Type *ret,
                  Param *plist, u32 np, Block *body);

Decl *d_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init, int mut);

const Program *prog(Decl **list, u32 n);

void reset_pool(void);

u32 t_rva_of(Codegen *cg, SecId s);

void check_fixups(Codegen *cg, const u8 *img, const char *tag);

void test_struct(void);

void test_nest(void);

void test_arr(void);

extern int g_fail;

extern Expr  exprs[POOL];

extern u32 n_exprs;

extern Stmt  stmts[POOL];

extern u32 n_stmts;

extern Block blocks[POOL];

extern u32 n_blocks;

extern u32 n_params;

extern Field fields[POOL];

extern u32 n_fields;

extern FieldInit finits[POOL];

extern u32 n_finits;

extern Decl  decls[POOL];

extern u32 n_decls;

extern Type  types[POOL];

extern u32 n_types;

extern const u8 *t_src;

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

#endif
