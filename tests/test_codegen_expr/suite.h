/* test_codegen_expr.c — host unit tests for stage 4 expression emission
   (own main, style of tests/test_lexer.c, no test framework). The AST is
   built by hand from the node layouts of parser.h, so the tests link the
   backend only and check exactly what it consumes: emitted instruction
   bytes for the minimal/rich expression forms, compile-time folding
   (sema_const-level §8.6 L3 forms through codegen_fold.c) and the
   canonical 64-bit re-extension of narrow values, on both targets. */

#ifndef POMEHA_TEST_CODEGEN_EXPR_SUITE_H
#define POMEHA_TEST_CODEGEN_EXPR_SUITE_H

#include <stdio.h>

#include <string.h>

#include "../../src/codegen.h"

/* ---- hand-built AST: static node pools and small builders ---- */
#define POOL 512

void ck(int ok, const char *name);

int byte_at(const u8 *buf, u32 off, u8 v);

u32 rd32(const u8 *p);

u16 rd16(const u8 *p);

u64 rd64(const u8 *p);

u32 soff(const char *pat, u32 rel)   /* name slice from the source */;

Slice sl(const char *pat, u32 rel, u32 len);

Type *test_codegen_expr_ty_prim(int prim);

Type *test_codegen_expr_ty_ptr(Type *inner);

Type *ty_array(u64 len, Type *elem);

Expr *ex(int kind);

Expr *e_int(u64 v);

Expr *e_ident(const char *pat, u32 rel, u32 len);

Expr *e_bin(int op, Expr *l, Expr *r);

Expr *e_un(int op, Expr *x);

Expr *e_cast(Type *t, Expr *x);

Expr *e_call(const char *pat, u32 rel, u32 len, Expr **args, u32 n);

Expr *e_index(Expr *b, Expr *i);

Expr *e_array(Expr **elems, u32 n);

Stmt *st(int kind);

Stmt *st_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init, int mut);

Stmt *st_assign(Expr *target, Expr *value);

Stmt *st_if(Expr *c, Block *thenb, Block *elseb);

Stmt *st_ret(Expr *v);

Block *blk(Stmt **list, u32 n);

Decl *d_fn(const char *pat, u32 rel, u32 len, Type *ret,
                  Param *plist, u32 np, Block *body);

Decl *d_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init, int mut);

const Program *prog(Decl **list, u32 n);

void reset_pool(void);

u32 t_rva_of(Codegen *cg, SecId s);

void check_fixups(Codegen *cg, const u8 *img, const char *tag);

void test_min(void);

void test_rich(void);

void test_fold(void);

void test_narrow(void);

extern int g_fail;

extern Expr  exprs[POOL];

extern u32 n_exprs;

extern Stmt  stmts[POOL];

extern u32 n_stmts;

extern Block blocks[POOL];

extern u32 n_blocks;

extern Param params[POOL];

extern u32 n_params;

extern u32 n_fields;

extern u32 n_finits;

extern Decl  decls[POOL];

extern u32 n_decls;

extern Type  types[POOL];

extern u32 n_types;

extern const u8 *t_src;

/* ---- MIN: fn main() -> i32 { return 42; } ---- */
static const char MIN_SRC[] = "fn main() -> i32 { return 42; }";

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

/* ---- FOLD: constant folding rules of syntax.md §6.3 / §8.6 ---- */
static const char FOLD_SRC[] =
    "fn main() -> i32 {\n"
    "    let x: u64 = (1 << 70) as u32;\n"
    "    let y: u8 = 300 as u8 + 12;\n"
    "    let n: i16 = -5;\n"
    "    let z: u64 = 1 << 40;\n"
    "    return y as i32;\n"
    "}\n";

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

#endif
