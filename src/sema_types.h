/* sema_types: the fact tables of one sema run (included by sema.h). */
#ifndef POMEHA_SEMA_TYPES_H
#define POMEHA_SEMA_TYPES_H

#include "parser.h"

/* Name-table entries of one run (docs/ast.md §1: what a stage computes
   from the tree lives in that stage's own structures; the AST records
   syntax only). Both are allocated from the arena and owned by Sema. */
typedef struct { Slice name; const Decl *decl; } SemaTop;      /* one top-level item */
typedef struct { Slice name; const Type *ty; u8 mut; } SemaLoc;   /* one local binding */

/* One union member fact (docs/ast.md §7.1: layout facts sema must record
   per resolved union declaration). name is the member name as written;
   ty is the member's written Type tree, read-only and stable (the AST is
   never rewritten, §1 there) — a named member type's own row is found by
   its name in stbl, identity follows the name. size and align are the
   member type's size and alignment under the struct field rule
   (syntax.md §4.6): 1/2/4/8 by primitive width (bool 1), 8 for pointers,
   arrays as elem size * len at the element's alignment, composites their
   own row facts (computed recursively through the same state machine).
   The member's offset is not recorded: every member's offset is 0, all
   members overlap on the union's first byte (docs/ast.md §7.1). */
typedef struct {
    Slice name;
    const Type *ty;
    u32 size;
    u32 align;
} SemaMember;   /* 24 bytes */

/* Struct and union layout facts (syntax.md §4.6 and §4.7; docs/ast.md
   §10.1: the stage's own structures). One row per struct or union
   declaration; size and align are computed on first use by check_type.
   Struct row (is_union = 0, rule unchanged): fields in declaration order
   at natural alignment, struct alignment = max field alignment, size
   rounded up to it. Union row (is_union = 1): every member at offset 0,
   union alignment = max member alignment, union size = the largest
   member size rounded up to that alignment, and the bytes from the
   largest member's end to the union's end are padding, written 0 and
   never read. Worked example (syntax.md §4.7): union V { a: [3]u8,
   b: u16 } — member sizes 3 and 2, both at offset 0, alignment
   max(1, 2) = 2, size 3 rounded up to 2 = 4, byte 3 padding. A
   composite member (struct- or union-typed) contributes its own row's
   size and alignment. state: 0 unseen, 1 computing (cycle detection over
   structs and unions as one graph — a recursive value chain through
   value fields and members is a compile error), 2 done. Union-only
   fields: is_union, members/nmembers (one SemaMember per member in
   declaration order, one arena bump; NULL/0 for struct rows). */
typedef struct {
    Slice name;
    const Decl *decl;
    u32 size;
    u32 align;
    u8 state;
    u8 is_union;
    u32 nmembers;
    SemaMember *members;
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
    SemaStruct *stbl;  /* struct and union layout facts, rows added on
                          first use; the row's is_union flag selects the
                          layout rule (§4.6 struct, §4.7 union) */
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
    u8   lit_pos;      /* position of the value being checked, for the
                          union reading of a { ... } literal (docs/ast.md
                          §7.1): 0 = other position (the union reading is
                          rejected there), 1 = initializer of a union-typed
                          binding (ST_LET.init or DE_LET.init), 2 = element
                          of an array literal of union type, 3 = entry
                          value of a union-typed field or member inside an
                          enclosing literal. Set before the position's
                          value is checked and restored after, explicit
                          walk state like in_loop and fn_ret; reset to 0
                          by sema_init. */
} Sema;

#endif
