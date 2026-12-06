/* sema.h — pomeha stage 3 interface: semantic-check state. Consumes the
   T9 parser AST (parser.h) read-only; checks only, never rewrites
   (architecture.md §1–§2). The rule set is docs/syntax.md v0.2 §2–§11
   plus the struct rules of §4.6 (addition A1, task T21): declaration
   resolution, explicit operand, assignment and call type rules, const
   rules, the entry check, struct layout facts. Nothing the parser already
   enforces (lvalue shape, const subset, mandatory annotations and
   initializers) is repeated here. */

#ifndef POMEHA_SEMA_H
#define POMEHA_SEMA_H

#include "parser.h"

/* Sema's own static block (docs/ast.md §10.1: the semantic facts are
   static fixed blocks owned by their stage). One home for the capacity,
   same pattern as TOKEN_ARENA_BYTES and AST_ARENA_BYTES. It holds the
   name tables and the constant-evaluation workspace of one run; the
   values grow with the program, so exhaustion is possible and becomes
   sema's own first-error stop, like every arena exhaustion (§10.1). */
#define SEMA_ARENA_BYTES 33554432uLL   /* 32 MiB */

/* Name-table entries of one run (docs/ast.md §1: what a stage computes
   from the tree lives in that stage's own structures; the AST records
   syntax only). Both are allocated from the arena and owned by Sema. */
typedef struct { Slice name; const Decl *decl; } SemaTop;      /* one top-level item */
typedef struct { Slice name; const Type *ty; u8 mut; } SemaLoc;   /* one local binding */

/* Struct layout facts (syntax.md §4.6; docs/ast.md §10.1: the stage's own
   structures). One row per struct declaration; size and align are computed
   on first use by check_type (fields in declaration order at natural
   alignment, struct alignment = max field alignment, size rounded up to
   it). state: 0 unseen, 1 computing (cycle detection), 2 done. */
typedef struct {
    Slice name;
    const Decl *decl;
    u32 size;
    u32 align;
    u8 state;
} SemaStruct;

/* Semantic-check state: all state explicit in this struct, no globals,
   same shape as Lexer and Parser. First error, sticky, consistent with
   the earlier stages: once err is 1, every later sema_run returns 1
   without side effects and the recorded position and message stay
   unchanged. The position is the span of the node the failing check
   rejected (types have no span: their errors report the containing
   construct, docs/ast.md §4). */
typedef struct {
    const u8 *src;     /* file bytes; name slices point here and stay
                          alive for the whole run (docs/ast.md §2) */

    /* one static block owned by this stage (docs/ast.md §10.1) */
    Arena arena;

    /* first error, sticky */
    u8   err;
    u32  err_file;     /* file index of the failing node, 0 for one file */
    u32  err_line;     /* position of the first error, 1-based */
    u32  err_col;
    const char *err_msg;   /* static message, or err_buf for formatted ones */
    char err_buf[96];  /* formatted "expected X, found Y" / "duplicate
                          name 'x'" messages */

    /* walk state of the current run, all explicit */
    SemaTop *top;      /* top-level names, pass 1, in source order */
    u32  ntop;
    SemaStruct *stbl;  /* struct layout facts, rows added on first use */
    u32  nstbl;
    SemaLoc *loc;      /* local bindings; entries [loc_base, nloc) are the
                          current function's VISIBLE scope (a block exit
                          truncates nloc: scope ends with the enclosing
                          block, syntax.md §5) */
    u32  nloc;
    u32  loc_cap;      /* allocated capacity of loc (grows in the arena) */
    u32  loc_base;
    u32  nloc_all;     /* high-water of this function's declarations,
                          closed scopes included: names are unique per
                          function even across sibling blocks (§5) */
    u8   in_loop;      /* 1 inside a while body: break/continue legal */
    const Type *fn_ret;    /* current function's return type; NULL = void */
} Sema;

/* Reset the state for one run over the bytes [src, src+len). Resets the
   arena (the previous run's tables die here — bulk free is the only
   free, docs/ast.md §10.2). No allocation. */
void sema_init(Sema *sm, const u8 *src);

/* Check one parsed program. Returns 0 when every check passes, 1 on the
   first error (recorded in the state; the AST is never modified and
   nothing is written back into it, docs/ast.md §1 and §11). The program
   must be the unchanged output of a successful parser_run over the same
   src; on a parse error the pipeline never reaches stage 3. */
int sema_run(Sema *sm, const Program *prog);

#endif /* POMEHA_SEMA_H */
