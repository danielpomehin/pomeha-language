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

#ifndef POMEHA_TEST_CODEGEN_ALIGN_SUITE_H
#define POMEHA_TEST_CODEGEN_ALIGN_SUITE_H

#include <stdio.h>

#include <string.h>

#include "../../src/codegen.h"

/* ---- hand-built AST: static node pools and small builders (same as
   tests/test_codegen.c; only the node kinds these programs use) ---- */
#define POOL 512

void ck(int ok, const char *name);

u32 rd32(const u8 *p);

u64 rd64(const u8 *p);

u32 t_rva_of(Codegen *cg, SecId s);

void check_fixups(Codegen *cg, const u8 *img, const char *tag);

int find_bytes(const u8 *buf, u32 used, const u8 *pat, u32 plen);

int count_op(const u8 *buf, u32 used, const u8 *pat, u32 plen,
                    const u8 *excl, u32 nexcl);

void scan_zero_stores(const u8 *t, u32 used, u32 z[4]);

u32 soff(const char *pat, u32 rel);

Slice sl(const char *pat, u32 rel, u32 len);

Type *test_codegen_align_ty_prim(int prim);

Type *ty_array(u64 len, Type *elem);

Type *ty_named(const char *pat, u32 rel, u32 len);

Expr *ex(int kind);

Expr *e_int(u64 v);

Expr *e_ident(const char *pat, u32 rel, u32 len);

Expr *e_bin(int op, Expr *l, Expr *r);

Expr *e_cast(Type *t, Expr *x);

Expr *e_size_of(Type *t);

Expr *e_field(Expr *base, const char *pat, u32 rel, u32 len);

Expr *e_array(Expr **elems, u32 n);

FieldInit *finit(const char *pat, u32 rel, u32 len, Expr *val);

Expr *e_struct(FieldInit *list, u32 n);

Field *fld(const char *pat, u32 rel, u32 len, Type *t);

Decl *d_struct(const char *pat, u32 rel, u32 len, Field *flist, u32 nf);

Decl *d_union(const char *pat, u32 rel, u32 len, Field *flist, u32 nf);

Stmt *st_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init,
                    int mut);

Stmt *st_assign(Expr *target, Expr *value);

Stmt *st_ret(Expr *v);

Block *blk(Stmt **list, u32 n);

Decl *d_fn(const char *pat, u32 rel, u32 len, Type *ret,
                  Param *plist, u32 np, Block *body);

Decl *d_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init,
                   int mut);

const Program *prog(Decl **list, u32 n);

void reset_pool(void);

u32 build_a6(Decl **list);

void test_align_locals(void);

void test_align_deep(void);

void test_align_globals(void);

extern int g_fail;

extern Expr  exprs[POOL];

extern u32 n_exprs;

extern Stmt  stmts[POOL];

extern u32 n_stmts;

extern Block blocks[POOL];

extern u32 n_blocks;

extern Field fields[POOL];

extern u32 n_fields;

extern FieldInit finits[POOL];

extern u32 n_finits;

extern Decl  decls[POOL];

extern u32 n_decls;

extern Type  types[POOL];

extern u32 n_types;

extern const u8 *t_src;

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

#endif
