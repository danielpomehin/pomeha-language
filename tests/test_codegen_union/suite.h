/* test_codegen_union.c — host unit tests for stage 4 union emission
   (own main, no test framework). Hand-built ASTs from parser.h layouts;
   the tests link the backend only: union literals lower zero-then-store,
   every member sits at offset 0, mixed member stores overwrite the whole
   storage, and the union view's size/alignment facts flow into the byte
   patterns, on both targets. */

#ifndef POMEHA_TEST_CODEGEN_UNION_SUITE_H
#define POMEHA_TEST_CODEGEN_UNION_SUITE_H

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

Type *test_codegen_union_ty_prim(int prim);

Type *test_codegen_union_ty_ptr(Type *inner);

Type *ty_array(u64 len, Type *elem);

Type *ty_named(const char *pat, u32 rel, u32 len);

Expr *ex(int kind);

Expr *e_int(u64 v);

Expr *e_ident(const char *pat, u32 rel, u32 len);

Expr *e_bin(int op, Expr *l, Expr *r);

Expr *e_un(int op, Expr *x);

Expr *e_cast(Type *t, Expr *x);

Expr *e_index(Expr *b, Expr *i);

Expr *e_array(Expr **elems, u32 n);

FieldInit *finit(const char *pat, u32 rel, u32 len, Expr *val);

Expr *e_struct(FieldInit *list, u32 n);

Expr *e_field(Expr *base, const char *pat, u32 rel, u32 len);

Field *fld(const char *pat, u32 rel, u32 len, Type *t);

Decl *d_struct(const char *pat, u32 rel, u32 len, Field *flist, u32 nf);

Decl *d_union(const char *pat, u32 rel, u32 len, Field *flist, u32 nf);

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

int find_bytes(const u8 *buf, u32 used, const u8 *pat, u32 plen);

int count_op(const u8 *buf, u32 used, const u8 *pat, u32 plen,
                    const u8 *excl, u32 nexcl);

void scan_zero_stores(const u8 *t, u32 used, u32 z[4]);

void test_union(void);

void test_union_mix(void);

void test_union_facts(void);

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

#endif
