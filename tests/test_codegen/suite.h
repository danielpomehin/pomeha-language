/* test_codegen.c — host unit tests for stage 4 codegen and the PE32+
   writer (own main, style of tests/test_lexer.c, no test framework; the
   PE32+ writer's own layout and .reloc tests are in tests/test_pe.c).
   The AST is built by hand from the node layouts of parser.h (plain
   structs, static storage), so the tests link codegen.c + pe.c only and
   check exactly what the backend consumes: emitted instruction bytes,
   PE32+ header and section layout, and that every fixup resolves. */

#ifndef POMEHA_TEST_CODEGEN_SUITE_H
#define POMEHA_TEST_CODEGEN_SUITE_H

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

Type *test_codegen_ty_prim(int prim);

Type *test_codegen_ty_ptr(Type *inner);

Type *ty_array(u64 len, Type *elem);

Type *ty_named(const char *pat, u32 rel, u32 len);

Expr *ex(int kind);

Expr *e_int(u64 v);

Expr *e_ident(const char *pat, u32 rel, u32 len);

Expr *e_bin(int op, Expr *l, Expr *r);

Expr *e_un(int op, Expr *x);

Expr *e_cast(Type *t, Expr *x);

Expr *e_size_of(Type *t);

Expr *e_call(const char *pat, u32 rel, u32 len, Expr **args, u32 n);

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

int find_bytes(const u8 *buf, u32 used, const u8 *pat, u32 plen);

int count_op(const u8 *buf, u32 used, const u8 *pat, u32 plen,
                    const u8 *excl, u32 nexcl);

void scan_zero_stores(const u8 *t, u32 used, u32 z[4]);

void test_min(void);

void test_rich(void);

void test_fold(void);

void test_narrow(void);

void test_struct(void);

void test_nest(void);

void test_arr(void);

void test_union(void);

void test_union_mix(void);

void test_union_facts(void);

void test_size_of(void);

extern int g_fail;

extern Expr  exprs[POOL];

extern u32 n_exprs;

extern Stmt  stmts[POOL];

extern u32 n_stmts;

extern Block blocks[POOL];

extern u32 n_blocks;

extern Param params[POOL];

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

#include "data1.h"

#endif
