/* test_codegen_sizeof.c — host unit tests for folded size_of emission
   (own main, no test framework). Hand-built ASTs from parser.h layouts;
   the tests link the backend only and check that every size_of form folds
   to the u64 byte constant of its type through the derived type views, on
   both targets (docs/syntax.md §8.8, docs/backend.md). */

#ifndef POMEHA_TEST_CODEGEN_SIZEOF_SUITE_H
#define POMEHA_TEST_CODEGEN_SIZEOF_SUITE_H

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

Type *test_codegen_sizeof_ty_prim(int prim);

Type *test_codegen_sizeof_ty_ptr(Type *inner);

Type *ty_array(u64 len, Type *elem);

Type *ty_named(const char *pat, u32 rel, u32 len);

Expr *ex(int kind);

Expr *e_int(u64 v);

Expr *e_bin(int op, Expr *l, Expr *r);

Expr *e_cast(Type *t, Expr *x);

Expr *e_size_of(Type *t);

Field *fld(const char *pat, u32 rel, u32 len, Type *t);

Decl *d_struct(const char *pat, u32 rel, u32 len, Field *flist, u32 nf);

Decl *d_union(const char *pat, u32 rel, u32 len, Field *flist, u32 nf);

Stmt *st(int kind);

Stmt *st_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init, int mut);

Stmt *st_ret(Expr *v);

Block *blk(Stmt **list, u32 n);

Decl *d_fn(const char *pat, u32 rel, u32 len, Type *ret,
                  Param *plist, u32 np, Block *body);

const Program *prog(Decl **list, u32 n);

void reset_pool(void);

u32 t_rva_of(Codegen *cg, SecId s);

void check_fixups(Codegen *cg, const u8 *img, const char *tag);

int find_bytes(const u8 *buf, u32 used, const u8 *pat, u32 plen);

void test_size_of(void);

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

extern u32 n_finits;

extern Decl  decls[POOL];

extern u32 n_decls;

extern Type  types[POOL];

extern u32 n_types;

extern const u8 *t_src;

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

#endif
