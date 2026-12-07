Status: draft v0.4 (2026-12-07; draft v0.2 by task T21, union by task T26, size_of by task T38)

# pomeha — AST node layout and memory model

Design record for T6, revised by T21 (addition A1 `struct`), T26 (addition A2 `union`) and T38 (addition A3 `size_of`). Decides: the shared token structure, the AST node kinds and their fixed C11 layouts, and the memory model of the compiler stages. Sources: docs/syntax.md v0.4 (the only syntax source) and docs/architecture.md v0.1 (pipeline, module layout, error funnel). This doc adds no syntax and no semantics: every node kind here restates a construct of docs/syntax.md §2–§12, and the kind sets are closed — everything in syntax.md §13 stays out. The T21 revision adds the struct material (TK_STRUCT, TK_DOT, TY_NAMED, DE_STRUCT + Field, EX_FIELD, EX_STRUCT_LIT + FieldInit) and touches nothing else. The T26 revision adds the union material (TK_UNION; union declarations as DE_STRUCT with an is_union flag, §7.1 here; union type references through TY_NAMED, union literals and member access through EX_STRUCT_LIT / EX_FIELD) and touches nothing else. The T38 revision adds the size_of material (EX_SIZE_OF, §5 here) and touches nothing else: no token kind is added — `size_of` is not a keyword and §3.3 of syntax.md is unchanged, the name lexes as TK_IDENT — and no node size changes (§10.3 here); every size, capacity and owner in this doc is fixed.

## 1. Principles

- Plain data. Nodes are structs of tag fields and payload fields. No behavior, no methods, no hidden state; what a stage computes from the tree lives in that stage's own structures.
- The AST records syntax only. No type annotations, no resolved references, no constant-eval results are stored in nodes: the semantic stage "checks only, never rewrites" (architecture.md §1) and records the facts codegen needs separately. The same tree is walked unchanged by stages 3 and 4.
- Explicit variants. One tag and one named union payload per node family; every variant is named and listed. Padding fields exist only to fix sizes: always written as 0, never read.
- Fixed C11, zero dependencies. Fixed-width typedefs (`u8 u16 u32 u64`) come from common.h (architecture.md §2). Sizes are pinned with `_Static_assert` (with messages, C11 form); the pinned values are in §10.3 and were verified to compile on x86_64 LP64 with `cc -std=c11 -Wall -Wextra -pedantic`.
- Minimal memory, then speed (PROJECT.md priorities 1–2). Fixed-size compact nodes; sibling lists are contiguous arrays in the arena (one bump per list, no per-node allocation header, no free list); children are 64-bit pointers, not pool indices — one indirection less on every walk, and the arena is already the pool; counts are u32.
- Parentheses `( e )` shape the tree during parsing but leave no node: grouping and precedence are already encoded by the tree shape. Whitespace and comments leave no token. Identifier text is never copied: names are (offset, length) slices into the source buffer, which stays alive for the whole run.
- Every node is fully initialized at creation, including padding; no node is ever partially built or read before complete.

## 2. Shared value types

C11; x86_64 host (LP64). Two value types are shared by tokens and nodes:

```c
typedef struct { u32 file; u32 line; u32 col; } Span;   /* 12 bytes */
typedef struct { u32 off; u32 len; } Slice;             /* 8 bytes */
```

- A Span locates the START of a token or node: `file` is the index into the loaded input files (source.h; 0 for a single-file run), `line` and `col` are 1-based. `col` counts BYTES since the last LF: tabs and CR are ordinary bytes, there is no tab expansion (§3.1 whitespace includes CR). End positions are derivable from token/node length; the diagnostic format prints the start only (architecture.md §3).
- A Slice references bytes in the source buffer: `off` is the byte offset, `len` the byte length. Consequence: one source file is at most 2^32-1 bytes; source.c enforces this limit.
- Span and Slice are never allocated standalone in an arena; they are embedded fields.

## 3. Token structure (lexer.h)

The lexer fills tokens; the parser consumes them. Token structures land in lexer.h (architecture.md §2); their contents are specified here.

### 3.1 TokenKind

56 kinds, stored as u8, in this fixed order:

- 14 keywords (§3.3): `TK_AS TK_BREAK TK_CONTINUE TK_ELSE TK_FALSE TK_FN TK_IF TK_LET TK_MUT TK_RETURN TK_STRUCT TK_TRUE TK_UNION TK_WHILE`
- 9 primitive type names (§3.3): `TK_T_BOOL TK_T_I8 TK_T_I16 TK_T_I32 TK_T_I64 TK_T_U8 TK_T_U16 TK_T_U32 TK_T_U64`
- 1 identifier: `TK_IDENT` (§3.2)
- 1 literal: `TK_INT_LIT` (§3.4)
- 30 symbols (§3.5): `TK_LPAREN TK_RPAREN TK_LBRACE TK_RBRACE TK_LBRACKET TK_RBRACKET TK_COMMA TK_SEMI TK_COLON TK_ARROW TK_ASSIGN TK_EQ TK_NE TK_LT TK_LE TK_GT TK_GE TK_PLUS TK_MINUS TK_STAR TK_SLASH TK_PERCENT TK_SHL TK_SHR TK_AMP TK_PIPE TK_CARET TK_TILDE TK_BANG TK_DOT`
- 1 terminator: `TK_EOF`

(14 + 9 + 1 + 1 + 30 + 1 = 56; the v0.1 prose here miscounted its own list as "52 kinds / 28 symbols", which lexer.h documented and T21 corrected.)

`true` and `false` are keyword tokens; the boolean literal becomes an EX_BOOL_LIT node (§5 here). `struct` is TK_STRUCT; `union` is TK_UNION (§4.7); `.` is TK_DOT, the field selector of EX_FIELD (§5). Lexical errors never produce tokens: the lexer reports through diag.h and aborts (fail-fast), so a token stream is always well-formed.

### 3.2 Token

```c
typedef struct {
    u8   kind;     /* TokenKind */
    u8   int_of;   /* TK_INT_LIT: 1 = digits exceed u64, value below is mod 2^64; else 0 */
    u16  pad;
    Span span;
    union {
        u64   int_val;  /* TK_INT_LIT: literal magnitude, mod 2^64 when int_of = 1 */
        Slice name;     /* TK_IDENT: source slice */
    } v;
} Token;   /* sizeof = 24, align 8 */
```

- Keyword, type-name and symbol tokens carry no value; `v` is not read for them.
- Integer literal: the lexical syntax has no magnitude limit (§3.4), so the token always forms. A literal can only be negative through unary `-` (§3.4), so the stored magnitude is the literal's own value. Every literal in a valid program fits u64 (the largest legal magnitude is 18446744073709551615 in a u64 context, §4.1), so `int_val` with `int_of` is exact wherever it matters; a literal with `int_of = 1` fits no type and the semantic stage rejects it (grammar accepts, checker rejects — syntax.md §12.3).
- The literal's radix (decimal/hex/binary) and its digits are not stored: no rule in syntax.md reads them; diagnostics point at the span.
- Maximal munch and reserved-word precedence (§3.6) are lexer behavior; they leave no trace in the token layout.

### 3.3 Token stream layout

All tokens of all input files are allocated contiguously in the token arena, files in CLI order; each file's run ends with one TK_EOF whose span is one past the file's last byte. The parser walks the array file by file. A stream of N tokens costs exactly 24·N bytes; there is no per-token header.

## 4. Type nodes (src/ast.h)

Types occur in parameters, return clauses, `let` statements (local and global), cast targets, struct fields and union members (§4.6, §4.7). A type is a small tree of four kinds:

```c
typedef enum { TY_PRIM, TY_PTR, TY_ARRAY, TY_NAMED } TypeKind;
typedef enum { PR_BOOL, PR_I8, PR_I16, PR_I32, PR_I64,
               PR_U8, PR_U16, PR_U32, PR_U64 } PrimKind;

typedef struct Type Type;
struct Type {
    u8 kind;      /* TypeKind */
    u8 prim;      /* TY_PRIM: PrimKind; else 0 */
    u8 int_of;    /* TY_ARRAY: 1 = length literal exceeds u64; else 0 */
    u8 pad;
    union {
        Type *inner;                          /* TY_PTR: pointee */
        struct { u64 len; Type *elem; } arr;  /* TY_ARRAY: [len]elem */
        Slice name;                           /* TY_NAMED: struct or union type name */
    } u;
};   /* sizeof = 24, align 8 */
```

- `type = { "*" } type_body` and `array_type = "[" integer_literal "]" type` (§12.2): each `*` is one TY_PTR; `[N]T` is one TY_ARRAY whose `len` is copied from the integer-literal token — the array length is not an expression node. `N >= 1` (§4.4) is a checker rule; the grammar accepts `[0]`.
- `named_type = identifier` (§12.2, v0.2): a TY_NAMED names the struct or union declaration of §7 with that name; it occurs wherever a struct or union type is written (`let p: Point`, `let c: Cell`, `*Point`, `[4]Cell`, struct fields, union members). The name is a source slice, never copied; the checker resolves it against the flat namespace and reports type errors at the containing construct. Whether the name denotes the struct or the union is a checker fact: the node records the written identifier only (§12.3).
- Types have no span: every type error reports the span of the construct containing the type (declaration, let, cast), which the checker already has.
- Type nodes are allocated per occurrence. The semantic stage may canonicalize types into its own tables; the AST never rewrites.

## 5. Expression nodes

Twelve kinds, the complete expression surface of the grammar (§8, §10, §12.2, §4.6, §4.7, §8.8):

| ExprKind | construct | payload |
|---|---|---|
| EX_INT_LIT | integer literal (§3.4) | u64 magnitude + `int_of` flag |
| EX_BOOL_LIT | `true` / `false` (§3.3) | u8, 0 or 1 |
| EX_IDENT | variable read (§3.2) | name Slice |
| EX_ARRAY_LIT | array literal (§10) | contiguous Expr elements + u32 count |
| EX_STRUCT_LIT | struct or union literal `{ f: e, ... }` (§4.6, §4.7) | contiguous FieldInit entries + u32 count |
| EX_FIELD | `x.f` field or member access (§4.6, §4.7) | base Expr, field name Slice |
| EX_INDEX | `e[i]` (§8.2) | base Expr, index Expr |
| EX_CALL | `callee(args)` (§6.4) | callee Expr, args + u32 count |
| EX_UNARY | `-` `~` `!` `*` `&` (§8.1 level 2) | UnaryOp tag, operand |
| EX_BINARY | the 16 binary operators (§8.1) | BinaryOp tag, lhs, rhs |
| EX_CAST | `e as T` (§8.7) | target Type, operand |
| EX_SIZE_OF | `size_of(T)` compile-time byte size (§8.8) | operand Type |

```c
typedef enum { EX_INT_LIT, EX_BOOL_LIT, EX_IDENT, EX_ARRAY_LIT,
               EX_STRUCT_LIT, EX_FIELD, EX_INDEX, EX_CALL, EX_UNARY,
               EX_BINARY, EX_CAST, EX_SIZE_OF } ExprKind;

typedef enum { U_NEG, U_BNOT, U_NOT, U_DEREF, U_ADDR } UnaryOp;    /* 5 */

typedef enum { B_ADD, B_SUB, B_MUL, B_DIV, B_MOD,
               B_SHL, B_SHR,
               B_LT, B_LE, B_GT, B_GE, B_EQ, B_NE,
               B_AND, B_XOR, B_OR } BinaryOp;                      /* 16 */

/* One struct literal entry: the field selector and its value. Defined
   after Expr; each references the other through pointers. */
typedef struct FieldInitS FieldInit;

typedef struct ExprS Expr;

typedef struct ExprS {
    u8   kind;     /* ExprKind */
    u8   op;       /* EX_UNARY: UnaryOp; EX_BINARY: BinaryOp; else 0 */
    u8   int_of;   /* EX_INT_LIT: as TK_INT_LIT; else 0 */
    u8   pad;
    Span span;
    union {
        u64        int_val;    /* EX_INT_LIT */
        u8         bool_val;   /* EX_BOOL_LIT */
        Slice      name;       /* EX_IDENT */
        struct { Expr *elems; u32 nelems; u32 pad; } arr;        /* EX_ARRAY_LIT */
        struct { FieldInit *inits; u32 ninits; u32 pad; } slit;  /* EX_STRUCT_LIT */
        struct { Expr *base; Slice name; } fld;                  /* EX_FIELD */
        struct { Expr *base; Expr *index; } idx;                 /* EX_INDEX */
        struct { Expr *callee; Expr *args; u32 nargs; u32 pad; } call;  /* EX_CALL */
        struct { Expr *operand; } un;                            /* EX_UNARY */
        struct { Expr *lhs; Expr *rhs; } bin;                    /* EX_BINARY */
        struct { Type *ty; Expr *operand; } cast;                /* EX_CAST */
        struct { Type *ty; } size_of;                            /* EX_SIZE_OF */
    } u;
} Expr;   /* sizeof = 40, align 8 */

struct FieldInitS { Slice name; Expr *val; };   /* 16 bytes */
```

- Position decides `*` (§12.3): prefix is U_DEREF inside EX_UNARY, infix is B_MUL inside EX_BINARY. There is one U_ADDR; its operand and any deref/index/field operands are lvalue-form expressions the checker restricts (§8.2).
- EX_STRUCT_LIT (v0.2, §4.6; v0.3, §4.7): the literal is a primary whose span is its `{` token; the type comes from the position's expected type, exactly like an array literal, and the same expected type decides the reading: the full field list for a struct-typed position, exactly one named member for a union-typed position (§12.3). Entries are one contiguous FieldInit array (one arena bump); the checker enforces the full explicit field list (every field, declaration order) for a struct and the one-member form for a union (§7.1 here). The empty form `{ }` parses with ninits 0 and is rejected by the checker with its count message, in both readings.
- EX_FIELD (v0.2, §4.6; §4.7): the base is a full expression (`x.f` on a binding, `(*p).f` after an explicit dereference, `a[i].f`); the selector is a source Slice, never copied. The node's span is its BASE's span (the START rule of §2, the same shape as EX_INDEX); the checker reports unknown-field and unknown-member errors at the node span.
- EX_SIZE_OF (v0.4, syntax.md §8.8): the form `size_of(T)` — the reserved name, then `(`, then exactly one type, then `)`. No token and no keyword: `size_of` lexes as TK_IDENT (§3.3 of syntax.md is unchanged), and the parser recognizes the construct in primary position as this exact name followed by `(` — it is written like a call but is not one (§6.4). Every other use of the name parses as ordinary identifier material and is a checker rejection per §8.8 (the Name class: not a function, local, parameter, global, struct field or union member name): declaration names, the call statement (`size_of(S);` is an ST_CALL whose reserved callee the checker rejects — §7 has no expression statements, the Position class of §8.8), a bare read (EX_IDENT), a field selector, and an identifier in a type position. The operand is parsed by the same `type` rule as after `:`, `->` and `as` (§12.3): one TY_PRIM / TY_PTR / TY_ARRAY / TY_NAMED tree — an identifier names a struct or union type, never a variable or parameter (for a local n, `size_of(n)` is the checker's unknown-name-in-type-position rejection; the argument is never read as a value) — and `)` must follow it directly: `size_of()` and `size_of(Point, Cell)` are parser syntax errors (the argument list is exactly one type), as is an operand that cannot start a type (`size_of(0)`). The node's span is the `size_of` token (the START rule of §2). The payload is the operand Type tree and nothing else: the node stores no resolved size (§1). Contract: sema resolves and validates the operand type; codegen folds the byte size from the AST layout via its existing cg layout helpers and emits the u64 constant (§8.8: the value is a property of the type alone, no runtime code exists for the form). Postfix suffixes over the form parse (`size_of(S)[i]`, `size_of(S)(x)`) and are checker rejections, exactly like every postfix chain (§12.3).
- EX_CALL.callee, EX_INDEX.base and EX_FIELD.base are full expressions: the grammar allows postfix chains such as `f(x)(y)`, `f(x)[i]` and `a[i].f.g` (§12.2), and deliberately accepts forms the checker rejects (§12.3) — only a top-level function name is callable (§6.4), only an array-typed expression is indexable (§8.2), and only a struct- or union-typed expression admits a field or member (§4.6, §4.7). The AST stores what was written; narrowing is semantic.
- Sibling lists (args, elems, inits) are contiguous arrays: one arena bump per list; the parent stores the pointer and the u32 count.
- There is no parentheses node and no operator-precedence node: the ladder of §8.1 is fully encoded by nesting EX_BINARY/EX_UNARY with their op tags.
- Literal typing rules L1–L4 and constant folding (§8.6) read these nodes; they add no fields. The AST stores the literal as written; the semantic stage decides its type.

## 6. Statement nodes

Eight kinds — the complete statement set of §7 ("`let`, assignment, `if`, `while`, `return`, `break`, `continue`, call statement"). There are no expression statements, no bare blocks, no labels: nothing else exists to map.

```c
typedef struct StmtS Stmt;
typedef struct { Stmt *stmts; u32 nstmts; u32 pad; } Block;   /* 16 bytes */

typedef enum { ST_LET, ST_ASSIGN, ST_IF, ST_WHILE,
               ST_RETURN, ST_BREAK, ST_CONTINUE, ST_CALL } StmtKind;

struct StmtS {
    u8   kind;     /* StmtKind */
    u8   mut;      /* ST_LET: 1 = 'let mut'; else 0 */
    u16  pad;
    Span span;
    union {
        struct { Slice name; Type *ty; Expr *init; } let;              /* ST_LET */
        struct { Expr *target; Expr *value; } assign;                  /* ST_ASSIGN */
        struct { Expr *cond; Block *then_blk; Block *else_blk; } ifsel;  /* ST_IF */
        struct { Expr *cond; Block *body; } wh;                        /* ST_WHILE */
        struct { Expr *value; } ret;                                   /* ST_RETURN */
        struct { Slice name; Expr *args; u32 nargs; u32 pad; } call;   /* ST_CALL */
        /* ST_BREAK, ST_CONTINUE: no payload */
    } u;
};   /* sizeof = 40, align 8 */
```

- ST_IF: `else_blk` is NULL when `else` is absent; there is no else-if kind (§7.1: a nested ST_IF inside the else block). Both blocks are allocated only when present.
- ST_ASSIGN.target is built only by the grammar rule `lvalue` (§12.2), so by construction it is an EX_IDENT, a U_DEREF chain, or an EX_INDEX / EX_FIELD chain over those — exactly the forms of §7.2 (`*p`, `**p`, `a[i]`, `(*p)[i]`, `*a[i]`, `a[i][j]`, `x.f`, `(*p).f`, `a[i].f`, `x.f.g`, `x.f[i]`, `*x.f`); parenthesized lvalue bases leave no node. The parser emits nothing else in target position; the checker enforces the type rules.
- ST_RETURN.value is NULL for `return;` and set for `return expr;` (§6.2). Body termination (§6.2) is a semantic check walked over Block/Stmt nodes.
- ST_CALL is the call statement (§6.5): grammar `call_statement = identifier "(" [ argument_list ] ")" ";"` — the callee is a bare identifier Slice; a returned value is simply not part of the statement.

## 7. Declaration nodes and program root

```c
typedef struct { Slice name; Type *ty; } Param;   /* 16 bytes */
typedef struct { Slice name; Type *ty; } Field;   /* 16 bytes, struct field (§4.6) or union member (§4.7) */

typedef enum { DE_FN, DE_LET, DE_STRUCT } DeclKind;

typedef struct {
    u8   kind;     /* DeclKind */
    u8   mut;      /* DE_LET: 1 = 'let mut'; else 0 */
    u8   is_union; /* DE_STRUCT: 1 = union declaration (§4.7, §7.1 here); else 0 */
    u8   pad;
    Span span;
    union {
        struct { Slice name; Type *ret; Param *params; u32 nparams; u32 pad; Block *body; } fn;
        struct { Slice name; Type *ty; Expr *init; } let;
        struct { Slice name; Field *fields; u32 nfields; u32 pad; } strct;   /* DE_STRUCT: struct (§4.6) or union (§4.7), per is_union */
    } u;
} Decl;   /* sizeof = 56, align 8 */

typedef struct { Decl *decls; u32 ndecls; u32 pad; } Program;   /* 16 bytes */
```

- DE_FN (§6.1): `ret` is NULL for a void function (no `-> R` clause); `params` is a contiguous Param array; `body` is the function's block. Recursion (§6.6) adds no node — it is name resolution.
- DE_LET (§5): a global. `init` is the constant initializer of §6.3, restricted per §8 here.
- DE_STRUCT (§4.6, v0.2; §4.7, v0.3): a struct (`is_union` = 0) or union (`is_union` = 1) declaration — one kind for both; the flag records the leading keyword, per the `mut`-flag precedent (ST_LET, DE_LET). No DE_UNION kind: `struct_decl` and `union_decl` share the grammar rules `field_list`/`field` (§12.2), the payload is byte-identical, and a duplicate variant would add a case to every consumer switch without adding a fact; the decision is recorded in §7.1 here. `fields` is a contiguous Field array in declaration order (struct fields or union members alike); the checker computes the layout facts into its own structures — offsets, alignment and size per §4.6 for a struct, the union facts of §7.1 here for a union — the AST records syntax only. Field types are full Type trees (primitives, pointers, arrays, nested TY_NAMED). Field name uniqueness, recursion and value rules are checker rules; the grammar accepts their shapes.
- Program is the parser's single output for one invocation: one flat declaration list in source order across all input files (§2 — one flat namespace). Declaration order carries no meaning; the semantic stage resolves names in two passes (§2).
- `main` gets no special node: it is an ordinary DE_FN; the entry check (exactly one `fn main() -> i32`, §2) is semantic.

### 7.1 Union declarations (v0.3, syntax.md §4.7)

The union material of §4.7, complete here: union parser and sema work is implementable from this subsection plus the shared entries it reuses — TY_NAMED (§4 here), EX_STRUCT_LIT and EX_FIELD (§5 here) — without re-reading syntax.md.

- Decision — declaration node shape: a union declaration is a DE_STRUCT with the header flag `is_union = 1` (§7 code above); there is no DE_UNION kind and the kind sets stay closed (DeclKind remains DE_FN, DE_LET, DE_STRUCT; Decl stays 56 bytes, §10.3). Recorded rationale: `struct_decl` and `union_decl` share the grammar rules `field_list` and `field` (§12.2), so the syntax payload — a name plus a contiguous Field array — is byte-identical; this doc already fixed one kind plus one keyword-derived u8 flag for exactly this shape of difference (`mut` on ST_LET and DE_LET); a second kind would duplicate the payload member and add a case to every consumer switch without adding a fact, while the flag keeps the variant explicit at each point where struct and union handling diverge (P3 explicitness, P4 token efficiency). The parser writes the flag from the leading keyword — `union` (TK_UNION) sets 1, `struct` (TK_STRUCT) sets 0 — and nothing reads it for DE_FN or DE_LET.
- Declaration grammar (§4.7, §12.2): `union Name { member: T, member2: T2 }`, top level only, comma-separated, at least one member, no trailing comma, no empty union — the parser rejects those shapes exactly as it rejects them for structs. Members are stored as the same contiguous Field array as struct fields, in declaration order, one arena bump per list: Field is the member's name Slice plus a full Type tree, and §4.7 allows any type as a member type — primitives, bool, pointers, arrays, structs (TY_NAMED), unions (TY_NAMED). Member names are stored as written: a duplicate member name is a checker error, and the union's own name is a flat-namespace name (§2) whose duplicate is a checker error (two passes, §2).
- Type reference: TY_NAMED, unchanged (§4 here). A union type is named by its identifier wherever a type is written — `let c: Cell`, `param: *Cell`, `field: [4]Cell`, a struct field, a union member, an array element. The node records the written identifier only; which declaration it binds to, struct or union, is resolution — a checker fact in sema's own tables, never an AST field. Identity follows the name, as for structs: two union types are the same type exactly when they have the same name, no aliasing between distinct declarations (§4.7).
- Initializer: EX_STRUCT_LIT + FieldInit, unchanged (§5 here). The grammar has one `{ ... }` literal rule (`struct_literal`, §12.2) and the position's expected type decides the reading (§12.3): a union literal is an EX_STRUCT_LIT in a union-typed position with exactly one FieldInit entry — the member's name Slice and a value expression of exactly the member's type (literal fit per §8.6 is a checker rule). Entries are stored as written, not as enforced: ninits 0 and ninits above 1 parse and are rejected by the checker with its count message, the empty form exactly as in the struct reading; an unknown member name and a wrong member value type are checker errors. A union literal is allowed only in a union-typed initializer position — the initializer of a union-typed binding (local ST_LET.init or global DE_LET.init), an element of an array literal of union type (§10), and the entry value of a union-typed field or member within an enclosing literal; any other position is the checker's "union literal outside a union-typed initializer" rejection. The parser builds the node wherever the grammar allows a primary, the same `{`-starts-no-other-expression reasoning as for structs (§12.3).
- Global initializers (§6.3, §8 here): a union global's DE_LET.init is an EX_STRUCT_LIT with exactly one entry whose value is a constant initializer — the const subset is unchanged, no new const forms; the image holds the member's bytes at offset 0 and 0 for every remaining byte of the union's size, no runtime initialization pass (§4.7).
- Member access: EX_FIELD, unchanged (§5 here). `c.m` on a union-typed expression and `(*p).m` through a pointer build the same node shape as struct field access; chains compose with field access and indexing in both directions (`n.u.num`, `c.halves[i]`, `u.s.f`). Member assignment `c.m = expr;` is ST_ASSIGN over the same EX_FIELD target shape as struct fields (§6 here), storing the member's type at the union's address, `mut` binding or pointer only. The checker resolves the selector against the union's member table and reports unknown-member errors at the node span; member syntax on a non-union expression and `.m` on a union pointer without an explicit dereference are checker rejections the grammar accepts.
- Layout facts sema must record (per resolved union declaration, into sema's own structures — the AST records none of them, §1): for every member, the resolved type with its size and alignment under the struct field rule (§4.6) — 1/2/4/8 by primitive width (bool 1), 8 for pointers and for composites (struct-typed, union-typed and array-of-composite members). Every member's offset is 0: all members overlap on the union's first byte, so there is no per-member offset table to compute, and `&c.m` is `*T` at offset 0 — the same address for every member. The union's alignment is the maximum member alignment; the union's size is the largest member size rounded up to that alignment; the bytes from the largest member's end to the union's end are padding, written 0 and never read. Example (§4.7): `union V { a: [3]u8, b: u16 }` — member sizes 3 and 2 at offsets 0 and 0, alignment max(1, 2) = 2, size 3 rounded up to 2 = 4, byte 3 padding; the initializer's defined effect covers the whole storage (member bytes at offset 0, 0 for the rest, locals and image alike — §4.7, §11.2), and codegen writes the full size from these facts.
- Recursion and copies (checker, over structs and unions as one graph): a union must not contain itself through value members, directly or indirectly — every chain of value fields and members through structs and unions alike must reach a primitive, a pointer or an array of those; a recursive value chain is a compile error. Pointers to the union itself, to structs and to other unions are fine, as are declaration order and mutual references (two-pass resolution, §2). Unions are storage, not values: whole-union assignment, argument passing and return are compile errors, the same rejections as for structs (§4.6) — no node or field is involved, the checker rejects at the construct.
- No discrimination (§4.7): there is no tag, no checking and no "current member", and sema records nothing of that kind — reading any member is defined and loads the bytes at the member's position with the member's type (a bool member applies the §4.2 raw-byte rules). Which member is meaningful is the program's own tag stored beside the union, fully explicit; nothing in the AST, sema or codegen tracks it.
- Rejected programs (§4.7), by class and stage: declaration — an empty union and a trailing comma (parser), a duplicate union name in the flat namespace, a duplicate member name, a recursive value chain (checker); literal — zero members, two or more members, an unknown member name, a member value of the wrong type, a union literal outside a union-typed initializer (parser builds, checker rejects); access and copy — an unknown member in access or assignment, member syntax on a non-union expression, `.m` on a union pointer without an explicit dereference, whole-union assignment, argument passing or return (checker).

## 8. Constant initializer subset

`DE_LET.init` admits only what §6.3 and the grammar restrict the parser to (§12.2, `const_initializer`):

- EX_INT_LIT, EX_BOOL_LIT
- EX_UNARY with U_NEG or U_BNOT
- EX_BINARY with B_ADD, B_SUB, B_MUL, B_DIV, B_MOD, B_SHL, B_SHR, B_AND, B_XOR, B_OR
- EX_CAST
- EX_ARRAY_LIT, nested (`const_initializer = const_expression | const_array`), which is how `[2][3]u8` globals are built
- EX_STRUCT_LIT, nested (`const_struct` in the grammar), which is how struct globals are built (every entry value is itself a constant initializer) and union globals (§4.7): exactly one entry, the named member, whose value is itself a constant initializer

No EX_IDENT, EX_CALL, EX_SIZE_OF, EX_INDEX, EX_FIELD, U_DEREF or U_ADDR node can appear in const position; the parser rejects them there — for EX_SIZE_OF this is the §8.8 Position rule that a size_of form cannot appear in a constant initializer (§6.3 of syntax.md keeps its list closed, so globals cannot use it). These are the ordinary expression nodes — no separate const-node family exists. Local `let` initializers (ST_LET.init) are unrestricted expressions (§5), including EX_ARRAY_LIT for array-typed bindings (§10) and EX_STRUCT_LIT for struct-typed (§4.6) and union-typed (§4.7) bindings. Compile-time evaluation of the subset (unbounded integers, per-`as` narrowing, fit check) is semantic work over these nodes.

## 9. Coverage: docs/syntax.md to token and node kinds

Every construct of docs/syntax.md v0.4, section by section; no gaps, nothing extra.

| syntax.md | representation |
|---|---|
| §2 program, one flat namespace, entry `fn main() -> i32` | Program; DE_FN / DE_LET; the entry rule is a semantic check, no node |
| §3.1 whitespace and `//` comments | dropped by the lexer: no token, no node |
| §3.2 identifiers | TK_IDENT with a name Slice; EX_IDENT for reads; name fields in Param, Field, ST_LET, DE_FN, DE_LET, DE_STRUCT, ST_CALL, EX_FIELD |
| §3.3 reserved words (14 keywords + 9 type names) | 23 dedicated TokenKinds (§3.1 here) |
| §3.4 integer literals, decimal/hex/binary | TK_INT_LIT, then EX_INT_LIT (u64 + overflow flag); radix not stored |
| §3.5 the 30 symbols | 30 dedicated TokenKinds |
| §3.6 maximal munch, reserved-word precedence | lexer behavior; no layout trace |
| §4.1 eight integer types, §4.2 bool | TY_PRIM with the 9 PrimKinds |
| §4.3 pointer `*T` | TY_PTR |
| §4.4 fixed-size array `[N]T`, N >= 1 | TY_ARRAY (u64 len + overflow flag; `N >= 1` is a checker rule) |
| §4.5 nothing else beyond §4.6 and §4.7 (no usize, floats, char, strings) | kind sets closed; no such kinds exist |
| §4.6 struct: declaration, named type, field access, literal | DE_STRUCT + Field; TY_NAMED; EX_FIELD; EX_STRUCT_LIT + FieldInit; layout facts are semantic, no AST fields |
| §4.7 union: declaration, named type, member access, literal | DE_STRUCT with is_union (§7.1 here); TY_NAMED; EX_FIELD; EX_STRUCT_LIT + FieldInit; layout facts are semantic, no AST fields |
| §5 let / let mut / globals / mandatory initializer / no shadowing | ST_LET and DE_LET (mut flag, name, type, init); scoping and name uniqueness are semantic |
| §6.1 function definition, params, optional `-> R` | DE_FN + Param array; ret NULL = void |
| §6.2 `return expr;` / `return;` / structural termination | ST_RETURN (value NULL = `return;`); termination is a semantic check over Block/Stmt |
| §6.3 constant initializer | DE_LET.init, restricted subset (§8 here) |
| §6.4 calls in expressions | EX_CALL |
| §6.5 call statement | ST_CALL |
| §6.6 recursion, mutual recursion | no node (name resolution, semantic) |
| §7.1 `if` / optional `else` block, no `else if` | ST_IF (else_blk NULL = absent; nested ST_IF inside the else block) |
| §7.2 assignment, lvalue forms | ST_ASSIGN; target restricted to EX_IDENT / U_DEREF / EX_INDEX chains by the parser's lvalue rule |
| §7.3 `while`, `break`, `continue` | ST_WHILE, ST_BREAK, ST_CONTINUE |
| §7.4 return | ST_RETURN |
| §7 complete statement set | the 8 StmtKinds and nothing else (no expression statements, bare blocks, labels) |
| §8.1 precedence and associativity | parser shapes EX_BINARY/EX_UNARY nesting; op tags carry the operator |
| §8.2 per-operator typing | op tags only; typing is semantic |
| §8.3 evaluation order, §8.4 no short-circuit | no nodes; evaluation semantics |
| §8.5 defined runtime edges | no nodes; semantics and backend |
| §8.6 literal typing L1–L4 | EX_INT_LIT stores the raw magnitude; typing is semantic |
| §8.7 casts `e as T` | EX_CAST (target Type node) |
| §8.8 `size_of(T)`: exactly one type operand, result u64, compile-time constant | EX_SIZE_OF (operand Type tree, §5 here); no token and no keyword — the name lexes as TK_IDENT and is recognized by name + `(` in primary position; sema resolves and validates the operand, codegen folds the size via its existing cg layout helpers; no resolved size stored |
| §9 pointers: deref, address-of, no arithmetic | U_DEREF, U_ADDR, TY_PTR; no other pointer forms |
| §10 arrays: literal, indexing, no decay, no `.len` | EX_ARRAY_LIT, EX_INDEX, TY_ARRAY; no length or decay nodes |
| §11 zero implicit behavior | checker guarantees; no AST fields |
| §12.1 lexical grammar | the TokenKind table (§3.1): 14 + 9 + TK_IDENT + TK_INT_LIT + 30 + TK_EOF = 56 |
| §12.2 `program`, `top_level_item` | Program; DE_FN / DE_LET / DE_STRUCT |
| §12.2 `function_definition`, `parameter_list`, `parameter`, `return_clause` | DE_FN, Param array, ret NULL or Type |
| §12.2 `global_let`, `const_initializer`, `const_array` | DE_LET with the §8 subset (nested EX_ARRAY_LIT) |
| §12.2 `struct_decl`, `union_decl`, `field_list`, `field` | DE_STRUCT + Field array, `is_union` selects the struct (§4.6) or union (§4.7) reading (§7, §7.1 here) |
| §12.2 `named_type` | TY_NAMED (§4 here) |
| §12.2 `struct_literal`, `field_init` | EX_STRUCT_LIT + FieldInit (§5 here; also the union literal, §4.7) |
| §12.2 `field_suffix` | EX_FIELD (§5 here) |
| §12.2 `block`, the 8 statement rules, `argument_list` | Block; the 8 StmtKinds; args slices |
| §12.2 `lvalue`, `lvalue_base`, `index_suffix`, `field_suffix` | ST_ASSIGN.target restriction (§6 here); parens transparent |
| §12.2 expression ladder (bitwise_or down to multiplicative) | EX_BINARY with B_OR B_XOR B_AND B_EQ B_NE B_LT B_LE B_GT B_GE B_SHL B_SHR B_ADD B_SUB B_MUL B_DIV B_MOD |
| §12.2 `cast`, `unary`, `unary_operator` | EX_CAST; EX_UNARY with U_NEG U_BNOT U_NOT U_DEREF U_ADDR |
| §12.2 `postfix`, `call_suffix`, `index_suffix`, `field_suffix` | EX_CALL / EX_INDEX / EX_FIELD chains |
| §12.2 `primary` (ident, int, bool, array literal, struct literal, parenthesized) | EX_IDENT, EX_INT_LIT, EX_BOOL_LIT, EX_ARRAY_LIT, EX_STRUCT_LIT; parenthesized leaves no node |
| §12.2 `type`, `type_body`, `array_type` | TY_PTR, TY_PRIM, TY_ARRAY |
| §12.3 parser notes | reflected here: lvalue restriction, const subset, position-decided `*` and type parsing |
| §13 out of scope | no kinds; all sets closed |
| §14 rationale | no nodes |
| §15 annotated example | expressible entirely with the kinds above (v0.2 adds the struct material of §4.6, v0.3 the union material of §4.7 here); used as the layout walkthrough test case |

## 10. Memory model

### 10.1 Arenas

Stages 1–2 allocate from static fixed-capacity bump arenas; there is no malloc and no other allocator in the compiler (architecture.md §2: the compiler sources call no C library and host contact is confined to four files). A static reservation costs address space only; resident memory is the bytes actually bumped, because untouched pages of a static block are never made resident by the host. This concerns the compiler's own memory; the no-`.bss` rule (docs/backend.md) is about emitted images, not the compiler.

```c
typedef struct { u8 *base; u64 cap; u64 used; } Arena;   /* in common.h */

void *arena_alloc(Arena *a, u64 size);   /* bump; returns 8-aligned memory;
                                            diagnostic + abort when used + size > cap */
void  arena_reset(Arena *a);             /* bulk free: used = 0 */
```

- One allocation rule: every arena allocation size is a multiple of 8 and every allocation is 8-aligned. All node sizes in §10.3 are multiples of 8; Span and Slice are never allocated standalone. There is no per-allocation header, no free list, no realloc, no chunk list: allocation is one pointer add (priority 2) and per-node overhead is zero (priority 1).
- Each arena's block is one static array owned by the stage that fills it: `static _Alignas(8) u8 <name>_mem[<NAME>_ARENA_BYTES];` — `_Alignas` is C11, no extensions.
- Capacities are named constants, one home each: `TOKEN_ARENA_BYTES` in lexer.h, `AST_ARENA_BYTES` in src/ast.h. v0.1 values: tokens 32 MiB (33554432 bytes, about 1.4M tokens at 24 bytes), AST 64 MiB (67108864 bytes, about 1.67M Expr-size nodes at 40 bytes). These are the explicit v0.1 program-size bounds; changing them means changing one constant.
- Exhaustion is reported through diag.h and aborts the run (architecture.md §3 fail-fast: no retry, no growth, no fallback). An exhausted arena is a diagnostic, not a silent limit.
- The same pattern governs later stages: the semantic facts and the codegen byte buffers are static fixed blocks of their owning stages, specified by their own design/implementation tasks. This doc fixes only the two arenas above and the rules both use.

### 10.2 Ownership and freeing

Ownership and bulk-free points, in full:

| Data | Written by | Read by | Freed (bulk) by |
|---|---|---|---|
| source buffers | source.c (IO) | lexer (bytes), semantic (name bytes) | main, after the run |
| token arena | stage 1 lexer | stage 2 parser | parser, as its last action of stage 2 |
| AST arena (Program and every node) | stage 2 parser | stage 3 semantic, stage 4 codegen | codegen, as its last action of stage 4 |
| semantic facts | stage 3 semantic | stage 4 codegen | semantic's design; the same last-reader rule |
| machine code buffers | stage 4 codegen | container writers | codegen (architecture.md §4; outside this doc) |

- "Freed" always means arena_reset (`used = 0`); there is no other free and no partial free. A reset point sits at the END of the named stage on the success path, after that stage's output is complete; freeing is thus ordered by data flow, never by a stage freeing what a later stage still reads.
- Failure path: the first diagnostic aborts the process (architecture.md §3); no teardown runs and the host reclaims everything. Ownership stays deterministic because the reset points are only on the success path.
- The tree is read-only from stage 3 on: semantic never rewrites or frees nodes (architecture.md §1), codegen never frees before it finishes reading.

### 10.3 Fixed sizes (x86_64 LP64; pinned with _Static_assert in src/ast.h)

| type | bytes | align |
|---|---|---|
| Span | 12 | 4 |
| Slice | 8 | 4 |
| Token | 24 | 8 |
| Type | 24 | 8 |
| Expr | 40 | 8 |
| FieldInit | 16 | 8 |
| Stmt | 40 | 8 |
| Block | 16 | 8 |
| Param | 16 | 8 |
| Field | 16 | 8 |
| Decl | 56 | 8 |
| Program | 16 | 8 |

Span and Slice are embedded-only; every other size is a multiple of 8, which is what makes the single 8-alignment allocation rule sufficient.

## 11. Stage contracts over this layout

Consistency with the pipeline of architecture.md §1–§2, stage by stage:

- Lexer (stage 1): fills the token arena (§3.3 here); drops whitespace and comments (§3.1); owns line/col tracking; reports lexical errors through diag and aborts, so its output is always a well-formed token array ending in TK_EOF per file.
- Parser (stage 2): walks the token array file by file; builds Program in the AST arena; enforces the grammar of §12.2 exactly, including the lvalue restriction on assignment targets and the const subset in DE_LET.init; resets the token arena as its last action. parser.h exposes the AST types and the parse entry point (architecture.md §2 anticipated src/ast.h for exactly this).
- Semantic (stage 3): reads the tree read-only; everything it must add — per-expression types, resolved function ids, the size_of operand resolution and validation (§5 here), literal fit decisions, const-eval results, termination flags, the entry check — lives in its own structures, designed by the semantic task, never as AST fields.
- Codegen (stage 4): reads the tree plus semantic facts; folds size_of forms into u64 constants from the AST layout via its existing cg layout helpers (§5 here); resets the AST arena last.
- main: owns no arena; frees the source buffers after the run (IO).

## 12. Explicit limits

- Program size: token arena 32 MiB, AST arena 64 MiB (§10.1); exceeding either is a diagnostic with abort.
- One source file is at most 2^32-1 bytes (Slice offsets, §2 here); identifier length is bounded only by that (syntax.md §3.2 sets no length limit).
- Integer literals with magnitude above u64 are rejected by the semantic stage via the `int_of` flag (§3.2, §5 here); they parse and flow through stages 1–2 unchanged.
- Kind sets are closed: any construct from syntax.md §13 needs new kinds and a new design task; nothing in these layouts reserves space for it.
