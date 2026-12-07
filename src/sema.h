/* sema.h — pomeha stage 3 interface: semantic-check state. Consumes the
   T9 parser AST (parser.h) read-only; checks only, never rewrites
   (architecture.md §1–§2). The rule set is docs/syntax.md v0.2 §2–§11
   plus the struct rules of §4.6 (addition A1, task T21), the union
   rules of §4.7 (addition A2, tasks T26/T31; the exact union rule set —
   layout facts, every acceptance and rejection with spans and message
   texts — stands in this header per docs/ast.md §7.1) and the size_of
   rules of §8.8 (addition A3, tasks T27/T39; the exact size_of rule set
   stands in this header per docs/ast.md §5): declaration
   resolution, explicit operand, assignment and call type rules, const
   rules, the entry check, struct and union layout facts, the size_of
   operand check. Nothing the
   parser already enforces (lvalue shape, const subset, mandatory
   annotations and initializers) is repeated here. */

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

/* --- Union checks (addition A2; docs/ast.md §7.1, complete here) --------
   The exact union rule set, so T33 (implementation) and T34 (codegen)
   rely only on this header. General rules:

   - Names and resolution: a union declaration is a DE_STRUCT with
     is_union = 1; its name is an ordinary flat-namespace name (§2), so
     the existing pass-1 duplicate check rejects a second declaration of
     the same name — text and span as for structs. A union type is named
     by its identifier wherever a type is written (let c: Cell, *Cell,
     [4]Cell, struct fields, union members): TY_NAMED records the written
     identifier only, resolution is a checker fact in stbl, and identity
     follows the name — two union types are the same type exactly when
     they have the same name, no aliasing between distinct declarations.
   - The parser already rejects an empty union and a trailing comma
     exactly as for structs; nothing here repeats it.
   - Unions are storage, not values: whole-union assignment, argument
     passing and return are compile errors — they join the struct copy
     rejections unchanged (same checks, same texts, same spans; their
     single home is sema.c); the checker rejects at the construct. A
     whole-union operation is any use of a union-typed value expression
     itself, as opposed to a member access through it.
   - No discrimination (§4.7): there is no tag, no checking and no
     "current member", and sema records nothing of that kind. Reading any
     member is defined and loads the bytes at the member's position with
     the member's type (a bool member applies the §4.2 raw-byte rules);
     which member is meaningful is the program's own tag stored beside
     the union.
   - Spans follow docs/ast.md §2: the START of the rejected node; types
     have no span, their errors report the containing construct. Member
     names carry no span (Slice, not node): a member-name error reports
     the containing construct's span.
   - Messages marked shared reuse the struct rule's text (sema.c);
     union-specific messages are given exactly. First error, sticky:
     a rejection records its position and message only if sm->err is
     still 0. ----------------------------------------------------------- */

/* Compute the layout-facts row of one union. Called where the type
   checker computes a row for a TY_NAMED resolved to a union declaration —
   the struct counterpart is unchanged, the row's is_union flag selects.
   Fills members/nmembers (one SemaMember per member, declaration order,
   one arena bump), then size and align per the SemaStruct comment, and
   runs the declaration checks:
   - duplicate member name: two members of this union with the same name —
     rejected at the declaration's span (row->decl->span; member names
     carry no span), message exactly "duplicate member '<name>'".
   - recursive value chain: the union containing itself through value
     members, directly or indirectly — every chain of value fields and
     members through structs and unions alike must reach a primitive, a
     pointer or an array of those; pointers to the union itself are fine,
     as are declaration order and mutual references (two-pass resolution,
     §2). Rejected by the shared recursion check at the declaration's
     span, message unchanged (the struct rule's text, sema.c).
   - member type resolution: a member type naming an unknown type, or a
     name bound to a non-compound declaration, is rejected by the shared
     type-resolution check at the declaration's span, message unchanged.
   Member facts are recorded even when a later check here rejects; the
   row is the codegen-visible shape (T34) only on the success path, and
   state leaves 1 only when every check passed. Returns 0 on success, 1
   when the first error was recorded here. */
int sema_check_union_decl(Sema *sm, const SemaStruct *row);

/* Check one union literal. Called at every EX_STRUCT_LIT whose expected
   type resolves to a union row; a struct-typed position takes the struct
   reading, unchanged, and a position with no compound expected type takes
   the existing struct-literal rejection, unchanged. The literal's span is
   its '{' token (docs/ast.md §5). Accepts exactly when sm->lit_pos is 1,
   2 or 3 (see Sema) AND the literal has exactly one FieldInit entry AND
   the entry name is a member of the row AND the value expression's type
   is exactly the member's type — integer literal fit per the L1–L4 rules
   as in any typed position; identity follows the name for TY_NAMED,
   structural equality otherwise; no implicit conversions. Rejections:
   - sm->lit_pos = 0 (any position outside the whitelist of Sema.lit_pos):
     message exactly "union literal outside a union-typed initializer" at
     the literal's span.
   - ninits = 0 or ninits > 1: the shared count message (the struct
     reading's text, sema.c — the same message in both readings, the
     empty form included) at the literal's span.
   - unknown member name in the entry: message exactly
     "unknown member '<name>'" at the literal's span.
   - value type not exactly the member's type: the shared "expected X,
     found Y" formatted message (the struct entry check's text, sema.c)
     reporting the member's resolved type and the value's type, at the
     value expression's span.
   A global's DE_LET.init additionally keeps the const subset unchanged
   (docs/ast.md §8): the entry value must be a constant initializer, no
   new const forms; the image holds the member's bytes at offset 0 and 0
   for every remaining byte of the union's size (T34 reads the row's
   size). Returns 0 on success, 1 when the first error was recorded
   here. */
int sema_check_union_lit(Sema *sm, const Expr *lit, const SemaStruct *row);

/* Resolve one member access. Called at every EX_FIELD whose base
   expression's type resolves to a union row: read access c.m and
   (*p).m through an explicit dereference, chains composing with field
   access and indexing in both directions (n.u.num, c.halves[i], u.s.f),
   and the same node shape as an ST_ASSIGN target for member assignment
   c.m = e. The node's span is its BASE's span (docs/ast.md §5). Accepts
   exactly when the selector names a member of the row; the expression's
   type is then exactly the member's type at offset 0, and &c.m is *T at
   the union's address — the same address for every member. Rejections:
   - unknown selector: message exactly "unknown member '<name>'" at the
     node span.
   - member syntax on a non-union expression, and .m on a union pointer
     without an explicit dereference, are rejected by the existing base
     checks (base-type and deref rules; texts unchanged, sema.c): a
     union-typed base must already be a value — a binding, a deref, or a
     field/index chain element — never a *Cell itself.
   Member assignment additionally follows the assignment rules: the
   binding must be mut or reached through a pointer, and the value type
   must be exactly the member's type (the shared "expected X, found Y"
   message at the value's span on mismatch); the store writes the
   member's type at the union's address. Whole-union assignment, argument
   passing and return stay compile errors per the general rules above.
   Returns a pointer to the member's fact row (an element of
   row->members), NULL when the first error was recorded here. */
const SemaMember *sema_check_union_member(Sema *sm, const Expr *fld,
                                          const SemaStruct *row);

/* --- size_of check (addition A3; syntax.md §8.8, docs/ast.md §5) -------
   The exact rule set, so later tasks rely only on this header. The form
   `size_of(T)` parses as one EX_SIZE_OF node (no token and no keyword:
   the name lexes as TK_IDENT, parser.h); the operand is one Type tree
   read by the same `type` rule as after ':', '->' and 'as' (§12.3).

   - Resolution: a TY_NAMED operand resolves through the type table
     exactly like every type position — an identifier here names a
     struct or union type, never a variable or parameter (for a local n,
     size_of(n) is the unknown-name rejection; the argument is never
     read as a value); a name bound to a fn or global is rejected by the
     same check. The operand is checked at the CTX_LET reading: a
     pointer operand checks its pointee's existence only (no layout
     through a pointer, §4.6), an array operand applies the §4.4 length
     rules, a struct or union operand computes its layout row on first
     use.
   - Result: the expression's type is u64 exactly, everywhere (§8.8);
     it is not a literal — no fit rule retypes it, and a non-u64
     position takes the ordinary "expected X, found Y" error. The value
     itself is codegen's fold (docs/ast.md §5): the node stores no
     resolved size and sema records none.
   - Name class (§3.2, §8.8): no function, local, parameter, global,
     struct field or union member may be named size_of — rejected at
     every declaration site with the declaration's span; every other use
     of the name (bare read, call statement, field selector, identifier
     in a type position) then fails the existing lookup with its own
     message and span. The parser already rejects the form's own classes
     (wrong argument count, an operand that cannot start a type, const
     position, array bounds — docs/ast.md §5, §8).
   - Spans: types have no span, so an operand rejection reports the
     form's span — the size_of token (docs/ast.md §5); a reserved-name
     declaration reports the declaration's span (fn / let / struct /
     union token; a parameter at the fn token; a field or member at the
     declaration's span — names carry no span of their own).

   Returns 0 on success — the expression's type is the stage's u64
   singleton — 1 when the first error was recorded here. */
int sema_check_size_of(Sema *sm, const Expr *e);

#endif /* POMEHA_SEMA_H */
