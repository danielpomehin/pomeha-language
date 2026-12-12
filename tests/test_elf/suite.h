/* test_elf.c — host unit tests for the ELF64 SysV writer (own main, style
   of tests/test_codegen.c, no test framework). The AST is built by hand
   from the node layouts of parser.h (plain structs, static storage), so
   the tests link codegen.c + elf.c + pe.c and check exactly what
   backend.md §7 defines: ELF and program header fields, section layout
   and offsets, fixup resolution values, and an explicit error on anything
   section 7 does not define. Assertions about emitted .text bytes or
   label offsets stay relative to the actual codegen output (those bytes
   are codegen.c's contract, tested by tests/test_codegen.c); the ELF
   layout math here mirrors §7.1 independently of elf.c. */

#ifndef POMEHA_TEST_ELF_SUITE_H
#define POMEHA_TEST_ELF_SUITE_H

#include <stdio.h>

#include <string.h>

#include "../../src/codegen.h"

/* ---- hand-built AST: static node pools and small builders ---- */
#define POOL 512

/* ---- ELF layout math mirrored from backend.md §7.1, independent of
   elf.c: the header page is 0x1000, .text starts there, .rodata follows
   contiguously inside the R+X segment, .data starts at the next 0x1000
   boundary, every vaddr = 0x400000 + file offset ---- */
#define T_BASE       0x400000uLL

#define T_SEG_ALIGN  0x1000uLL

void ck(int ok, const char *name);

u32 rd32(const u8 *p);

u16 rd16(const u8 *p);

u64 rd64(const u8 *p);

u32 soff(const char *pat, u32 rel)   /* name slice from the source */;

Slice sl(const char *pat, u32 rel, u32 len);

Type *test_elf_ty_prim(int prim);

Type *test_elf_ty_ptr(Type *inner);

Type *ty_array(u64 len, Type *elem);

Expr *ex(int kind);

Expr *e_int(u64 v);

Expr *e_ident(const char *pat, u32 rel, u32 len);

Expr *e_bin(int op, Expr *l, Expr *r);

Expr *e_un(int op, Expr *x);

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

u64 t_va_of(Codegen *cg, SecId s);

u64 t_doff(Codegen *cg)           /* file offset of the R+W segment */;

void check_fixups(Codegen *cg, const u8 *img, const char *tag);

void run_min(Codegen *cg);

void test_min(void);

void test_globals(void);

void test_abs64(void);

void expect_err(Codegen *cg, const char *want, const char *tag);

void test_errors(void);

extern int g_fail;

extern Expr  exprs[POOL];

extern u32 n_exprs;

extern Stmt  stmts[POOL];

extern u32 n_stmts;

extern Block blocks[POOL];

extern u32 n_blocks;

extern Param params[POOL];

extern u32 n_params;

extern Decl  decls[POOL];

extern u32 n_decls;

extern Type  types[POOL];

extern u32 n_types;

extern const u8 *t_src;

/* run one MIN program through codegen with the Linux target; returns the
   program source through *src_out for slice offsets */
static const char MIN_SRC[] = "fn main() -> i32 { return 42; }";

/* ---- GLB: calls, globals, if — exercises .rodata/.data layout and
   cross-section RIP fixups ---- */
static const char GLB_SRC[] =
    "fn add2(x: u64, y: u64) -> u64 {\n"
    "    return x + y;\n"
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

#endif
