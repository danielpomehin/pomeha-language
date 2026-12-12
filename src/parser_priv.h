/* parser.c — pomeha stage 2 core: arena, token stream, error reporting,
   statements and declarations (docs/syntax.md v0.4, docs/ast.md node
   layouts).

   Recursive descent over the token array with the sticky first-error
   model (parser.h): once err is set, later parser_run calls return the
   same program without side effects. Its files:
   - parser.c        the arena and token memory, name tables, error
                     helpers, the token cursor (cur/peek/adv/expect), AST
                     node allocation and fill helpers, list counting,
                     statements and blocks, function/global/struct
                     declarations, parse_program, parser_init/parser_run;
   - parser_expr.c   the type grammar and the full §8.1 expression ladder:
                     precedence levels, unary/postfix, calls, primary
                     forms, array/struct literals, size_of (§8.8), the
                     lvalue rule and the const-initializer check.
   The internals the two files share are declared in parser_internal.h;
   parser.h is the stage's only public contract (architecture.md §2). */

#ifndef POMEHA_PARSER_PRIV_H
#define POMEHA_PARSER_PRIV_H

#include <stddef.h>   /* NULL: freestanding header, no library functions */

#include "parser.h"

#include "parser_internal.h"

void *arena_alloc(Arena *a, u64 size);

void arena_reset(Arena *a);

char *parser_put_str(char *p, const char *s);

void set_err(Parser *ps, u32 line, u32 col, const char *msg);

void err_at_cur(Parser *ps, const char *msg);

int nest_enter(Parser *ps);

int chain_step(Parser *ps, u32 *chain);

void err_expected(Parser *ps, const char *what);

void err_const_op(Parser *ps, Span span, const char *op);

void err_arena(Parser *ps);

void err_count(Parser *ps);

void err_lex(Parser *ps);

u8 cur_kind(Parser *ps);

Token *cur_tok(Parser *ps);

u8 peek_kind(Parser *ps);

void adv(Parser *ps);

int expect(Parser *ps, u8 kind, const char *what);

int expect_ident(Parser *ps, Slice *out, const char *what);

void *ast_alloc(Parser *ps, u64 size);

void zero_mem(void *p, u64 n);

Expr *expr_alloc(Parser *ps);

Expr *expr_list_alloc(Parser *ps, u32 n);

Type *type_alloc(Parser *ps);

void expr_fill(Expr *e, u8 kind, u8 op, u8 int_of, Span span);

void stmt_fill(Stmt *s, u8 kind, u8 mut, Span span);

void decl_fill(Decl *d, u8 kind, u8 mut, u8 is_union, Span span);

u32 count_list(Parser *ps, u32 open_idx, u8 sep);

u32 count_stmts(Parser *ps, u32 brace_idx);

u32 count_decls(Parser *ps);

u8 prim_of(u8 kind);

/* ---- statements (docs/syntax.md §7, §12.2) ---- */
void parse_statement(Parser *ps, Stmt *out);

Block *parse_block_body(Parser *ps);

Block *parse_block(Parser *ps);

void parse_let_stmt(Parser *ps, Stmt *out);

void parse_assign_stmt(Parser *ps, Stmt *out);

void parse_if_stmt(Parser *ps, Stmt *out);

void parse_while_stmt(Parser *ps, Stmt *out);

void parse_return_stmt(Parser *ps, Stmt *out);

void parse_call_stmt(Parser *ps, Stmt *out);

void parse_statement(Parser *ps, Stmt *out);

void parse_fn_decl(Parser *ps, Decl *d);

void parse_global_let(Parser *ps, Decl *d);

void parse_struct_or_union_decl(Parser *ps, Decl *d, u8 is_union);

void parse_program(Parser *ps);

void parser_init(Parser *ps, u32 file, const u8 *src, u32 len);

const Program *parser_run(Parser *ps);

extern _Alignas(8) u8 token_mem[TOKEN_ARENA_BYTES];

extern _Alignas(8) u8 ast_mem[AST_ARENA_BYTES];

/* ---- names and messages ---- */
/* One name per TokenKind, in the fixed order of lexer.h, for error
   messages ("expected X, found Y"). */
static const char * const TOK_NAME[TK_EOF + 1] = {
    /* keywords */
    "'as'", "'break'", "'continue'", "'else'", "'false'", "'fn'",
    "'if'", "'let'", "'mut'", "'return'", "'struct'", "'true'", "'union'",
    "'while'",
    /* primitive type names */
    "'bool'", "'i8'", "'i16'", "'i32'", "'i64'",
    "'u8'", "'u16'", "'u32'", "'u64'",
    /* identifier and literal */
    "identifier", "integer literal",
    /* symbols */
    "'('", "')'", "'{'", "'}'", "'['", "']'",
    "','", "';'", "':'", "'->'", "'='", "'=='", "'!='",
    "'<'", "'<='", "'>'", "'>='", "'+'", "'-'", "'*'", "'/'",
    "'%'", "'<<'", "'>>'", "'&'", "'|'", "'^'", "'~'", "'!'", "'.'",
    /* terminator */
    "end of file",
};

extern const char * const UNARY_OP_NAME[5];

extern const char * const BINARY_OP_NAME[16];

#endif
