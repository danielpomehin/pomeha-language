/* parser.h — pomeha stage 2 interface: AST types, the arena and the parser
   state. Node kinds and C11 layouts are fixed by docs/ast.md §2–§7 (T6,
   size_of by T38); the grammar implemented over them is docs/syntax.md
   v0.4 §12.2 (size_of §8.8). Consumed by
   the semantic stage (architecture.md §2).

   Home note: architecture.md anticipated src/ast.h for the AST types and
   src/common.h for the fixed-width typedefs and the Arena. Neither file
   exists yet, so the AST types and the Arena live here until those tasks
   land; nothing outside this header may depend on their internals. */

#ifndef POMEHA_PARSER_H
#define POMEHA_PARSER_H

#include "lexer.h"

/* Fixed capacities (docs/ast.md §10.1): the v0.1 program-size bounds.
   TOKEN_ARENA_BYTES is homed in lexer.h by ast.md; lexer.h is frozen for
   this task, so the constant lives here until it moves. */
#define TOKEN_ARENA_BYTES 33554432uLL   /* 32 MiB, about 1.4M tokens at 24 bytes */
#define AST_ARENA_BYTES   67108864uLL   /* 64 MiB, about 1.67M Expr-size nodes */

/* Bump arena (docs/ast.md §10.1). Its home is src/common.h; common.h does
   not exist yet, so it is defined here until common.h lands. One static
   block per arena is owned by the stage that fills it (§10.1); the parser's
   two blocks are static arrays in parser.c and their Arena structs are
   fields of Parser. Every allocation size is a multiple of 8 and every
   allocation is 8-aligned; Span and Slice are never allocated standalone.
   No malloc anywhere: a static reservation costs address space only, and
   untouched pages never become resident (§10.1). */
typedef struct { u8 *base; u64 cap; u64 used; } Arena;

/* Bump: returns 8-aligned memory, or NULL when used + size would exceed cap.
   ast.md §10.1 has the exhaustion path go through diag.h ("diagnostic +
   abort"); diag.h does not exist yet, so the caller converts NULL into its
   own first-error stop (fail-fast, architecture.md §3). size is rounded up
   to a multiple of 8; size 0 returns the aligned current position. */
void *arena_alloc(Arena *a, u64 size);

/* Bulk free (docs/ast.md §10.2): the only free there is. */
void arena_reset(Arena *a);

/* ---- type nodes (docs/ast.md §4) ---- */

typedef enum { TY_PRIM, TY_PTR, TY_ARRAY, TY_NAMED } TypeKind;
typedef enum { PR_BOOL, PR_I8, PR_I16, PR_I32, PR_I64,
               PR_U8, PR_U16, PR_U32, PR_U64 } PrimKind;

typedef struct Type Type;
struct Type {
    u8 kind;      /* TypeKind */
    u8 prim;      /* TY_PRIM: PrimKind; else 0 */
    u8 int_of;    /* TY_ARRAY: 1 = length literal exceeds u64; else 0 */
    u8 pad;       /* always written as 0, never read */
    union {
        Type *inner;                          /* TY_PTR: pointee */
        struct { u64 len; Type *elem; } arr;  /* TY_ARRAY: [len]elem */
        Slice name;                           /* TY_NAMED: struct or union type name */
    } u;
};   /* sizeof = 24, align 8 */

/* Types have no span: every type error reports the span of the construct
   containing the type (ast.md §4). */

/* ---- expression nodes (docs/ast.md §5) ---- */

typedef enum { EX_INT_LIT, EX_BOOL_LIT, EX_IDENT, EX_ARRAY_LIT,
               EX_STRUCT_LIT, EX_FIELD, EX_INDEX, EX_CALL, EX_UNARY,
               EX_BINARY, EX_CAST, EX_SIZE_OF } ExprKind;

typedef enum { U_NEG, U_BNOT, U_NOT, U_DEREF, U_ADDR } UnaryOp;    /* 5 */

typedef enum { B_ADD, B_SUB, B_MUL, B_DIV, B_MOD,
               B_SHL, B_SHR,
               B_LT, B_LE, B_GT, B_GE, B_EQ, B_NE,
               B_AND, B_XOR, B_OR } BinaryOp;                      /* 16 */

/* One entry of a struct literal (docs/ast.md §5): the field selector and
   its value expression. 16 bytes, 8-aligned. Defined after Expr (each
   references the other through pointers). */
typedef struct FieldInitS FieldInit;

/* Declared with a tag so the self-referencing union members compile (the
   same tagged form docs/ast.md §6 uses for Stmt). */
typedef struct ExprS Expr;

typedef struct ExprS {
    u8   kind;     /* ExprKind */
    u8   op;       /* EX_UNARY: UnaryOp; EX_BINARY: BinaryOp; else 0 */
    u8   int_of;   /* EX_INT_LIT: as TK_INT_LIT; else 0 */
    u8   pad;      /* always written as 0, never read */
    Span span;     /* START of the node: the span of its first token; EX_STRUCT_LIT
                      spans its '{'; EX_FIELD spans its base's first token */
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

struct FieldInitS { Slice name; Expr *val; };
/* ---- statement nodes (docs/ast.md §6) ---- */

typedef struct StmtS Stmt;
typedef struct { Stmt *stmts; u32 nstmts; u32 pad; } Block;   /* 16 bytes */

typedef enum { ST_LET, ST_ASSIGN, ST_IF, ST_WHILE,
               ST_RETURN, ST_BREAK, ST_CONTINUE, ST_CALL } StmtKind;

struct StmtS {
    u8   kind;     /* StmtKind */
    u8   mut;      /* ST_LET: 1 = 'let mut'; else 0 */
    u16  pad;      /* always written as 0, never read */
    Span span;     /* START of the node: the span of its first token */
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

/* ---- declaration nodes and program root (docs/ast.md §7) ---- */

typedef struct { Slice name; Type *ty; } Param;   /* 16 bytes */
typedef struct { Slice name; Type *ty; } Field;   /* 16 bytes, struct field (syntax.md §4.6) or union member (§4.7) */

typedef enum { DE_FN, DE_LET, DE_STRUCT } DeclKind;

typedef struct {
    u8   kind;     /* DeclKind */
    u8   mut;      /* DE_LET: 1 = 'let mut'; else 0 */
    u8   is_union; /* DE_STRUCT: 1 = union declaration (docs/ast.md §7.1); else 0 */
    union {
        u8 is_builtin; /* DE_FN: 1 = 'fn builtin' form (syntax.md §6.4), bodyless;
                          else 0; offset 3 (docs/ast/03.md §7, T70); the parser
                          sets it from the written form (T76), default 0 */
        u8 pad;        /* byte 3's former name: decl_fill (parser_decl_fill.c)
                          still writes 'd->pad = 0' — exactly this flag's default
                          0 — so that name must keep compiling; switch that site
                          to 'd->is_builtin = 0' and drop this alias in T76 */
    };                 /* both names are the same byte, so every existing field
                          offset and the total size stay unchanged */
    Span span;     /* START of the node: the span of the 'fn' / 'let' /
                      'struct' / 'union' token */
    union {
        struct { Slice name; Type *ret; Param *params; u32 nparams; u32 pad; Block *body; } fn;
        struct { Slice name; Type *ty; Expr *init; } let;
        struct { Slice name; Field *fields; u32 nfields; u32 pad; } strct;
    } u;
} Decl;   /* sizeof = 56, align 8 */

typedef struct { Decl *decls; u32 ndecls; u32 pad; } Program;   /* 16 bytes */

/* Pinned sizes (docs/ast.md §10.3, x86_64 LP64). */
_Static_assert(sizeof(Type) == 24,    "Type must be 24 bytes (docs/ast.md 10.3)");
_Static_assert(sizeof(Expr) == 40,    "Expr must be 40 bytes (docs/ast.md 10.3)");
_Static_assert(sizeof(FieldInit) == 16, "FieldInit must be 16 bytes (docs/ast.md 10.3)");
_Static_assert(sizeof(Stmt) == 40,    "Stmt must be 40 bytes (docs/ast.md 10.3)");
_Static_assert(sizeof(Block) == 16,   "Block must be 16 bytes (docs/ast.md 10.3)");
_Static_assert(sizeof(Param) == 16,   "Param must be 16 bytes (docs/ast.md 10.3)");
_Static_assert(sizeof(Field) == 16,   "Field must be 16 bytes (docs/ast.md 10.3)");
_Static_assert(sizeof(Decl) == 56,    "Decl must be 56 bytes (docs/ast.md 10.3)");
_Static_assert(sizeof(Program) == 16, "Program must be 16 bytes (docs/ast.md 10.3)");
_Static_assert(_Alignof(Type) == 8 && _Alignof(Expr) == 8 && _Alignof(Stmt) == 8 &&
               _Alignof(Block) == 8 && _Alignof(Param) == 8 && _Alignof(Decl) == 8 &&
               _Alignof(Program) == 8,
               "AST nodes must be 8-aligned (docs/ast.md 10.3)");

/* ---- parser state: all state explicit in this struct, no globals ---- */

typedef struct {
    /* input: one file per run (main.c passes the CLI input). The flat
       multi-file list of ast.md §7 needs the token arena of ast.md §3.3
       filled by source.c; until then one run parses one file, and Program
       already holds the flat declaration list shape. */
    const u8 *src;
    u32 len;
    u32 file;          /* file index written into every Span of this run */

    Lexer lx;          /* stage 1 over src, driven by this parser; its
                          err_msg (static or lx.err_buf) stays valid here */

    /* token array (ast.md §3.3: the parser walks a token array). Filled by
       re-running the lexer into the token arena; ends with one TK_EOF. */
    Token *toks;
    u32 ntoks;
    u32 pos;           /* index of the current token; adv() never passes EOF */
    u32 nest;          /* open recursion depth (expressions, types, blocks), capped by PARSER_MAX_NEST */

    /* output */
    Program *prog;     /* AST arena; valid until the next parser_init */

    /* arenas. The blocks are static arrays in parser.c (one owner per
       block, ast.md §10.1); the token arena is reset by the parser as its
       last action of stage 2 (ast.md §11), the AST arena is reset by the
       next parser_init (codegen frees it in the full pipeline, §10.2). */
    Arena tok_arena;
    Arena ast_arena;

    /* first error, sticky, consistent with the lexer: once err is 1, every
       later parser_run returns NULL without side effects and the recorded
       position and message stay unchanged. */
    u8   err;
    u32  err_line;     /* position of the first error, 1-based */
    u32  err_col;
    const char *err_msg;   /* static message, or err_buf for formatted ones */
    char err_buf[96];  /* "expected X, found Y" / "operator X in ..." */
} Parser;

/* Reset the state for one run over bytes [src, src+len), file index `file`
   written into every Span. Resets both arenas (the previous run's Program
   dies here — bulk free is the only free, ast.md §10.2). No allocation. */
void parser_init(Parser *ps, u32 file, const u8 *src, u32 len);

/* Parse one run: lex the whole file into the token arena, then parse. On
   success resets the token arena (ast.md §11) and returns the Program in
   the AST arena. On the first error (lexical or syntactic) records position
   and message in the state and returns NULL; no recovery, and every later
   call returns NULL without side effects. */
const Program *parser_run(Parser *ps);

/* Explicit limits on tree depth, so that the recursive stages 3 and 4 never
   overflow the host stack: at most PARSER_MAX_NEST nested constructs (parens,
   prefix operators, array types, '*' in types, blocks, brackets) and at most
   PARSER_MAX_CHAIN left-associative operators, casts or postfix suffixes in
   one chain. Exceeding either is a parse error, never a crash. */
#define PARSER_MAX_NEST  128u
#define PARSER_MAX_CHAIN 128u

#endif /* POMEHA_PARSER_H */
