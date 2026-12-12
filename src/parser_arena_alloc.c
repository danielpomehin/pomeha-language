/* parser: arena_alloc, arena_reset, parser_put_str, set_err, err_at_cur, nest_enter, chain_step, err_expected, err_const_op, err_arena, err_count, err_lex, c.... */

#include "parser_priv.h"

/* Static arena blocks: one owner per block, reserved address space only
   (docs/ast.md §10.1). The token block is the stage-1 token arena of
   ast.md §3.3/§10.2, filled here from lexer_next until source.c lands; the
   AST block holds Program and every node. */
_Alignas(8) u8 token_mem[TOKEN_ARENA_BYTES];

_Alignas(8) u8 ast_mem[AST_ARENA_BYTES];

void *arena_alloc(Arena *a, u64 size)
{
    u64 n = (size + 7) & ~(u64)7;   /* every allocation 8-aligned, ast.md §10.1 */
    u8 *p;
    if (a->used + n > a->cap)
        return NULL;   /* caller reports through its first-error path */
    p = a->base + a->used;
    a->used += n;
    return p;
}

void arena_reset(Arena *a)
{
    a->used = 0;   /* bulk free is the only free (docs/ast.md §10.2) */
}

const char * const UNARY_OP_NAME[5] = {
    "-", "~", "!", "*", "&",   /* U_NEG .. U_ADDR */
};

const char * const BINARY_OP_NAME[16] = {
    "+", "-", "*", "/", "%", "<<", ">>",
    "<", "<=", ">", ">=", "==", "!=",
    "&", "|", "^",              /* B_ADD .. B_OR */
};

char *parser_put_str(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

/* Record the first error only (sticky): later calls change nothing. */
void set_err(Parser *ps, u32 line, u32 col, const char *msg)
{
    if (!ps->err) {
        ps->err = 1;
        ps->err_line = line;
        ps->err_col = col;
        ps->err_msg = msg;
    }
}

void err_at_cur(Parser *ps, const char *msg)
{
    Span s = ps->toks[ps->pos].span;
    set_err(ps, s.line, s.col, msg);
}

/* Depth limits (parser.h PARSER_MAX_NEST / PARSER_MAX_CHAIN). */
int nest_enter(Parser *ps)
{
    if (ps->nest >= PARSER_MAX_NEST) {
        err_at_cur(ps, "nesting too deep (limit 128)");
        return 0;
    }
    ps->nest++;
    return 1;
}

int chain_step(Parser *ps, u32 *chain)
{
    if (++*chain > PARSER_MAX_CHAIN) {
        err_at_cur(ps, "expression chain too long (limit 128)");
        return 0;
    }
    return 1;
}

/* "expected <what>, found <token>" at the current token. */
void err_expected(Parser *ps, const char *what)
{
    char *p;
    Span s;
    if (ps->err)
        return;
    s = ps->toks[ps->pos].span;
    p = ps->err_buf;
    p = parser_put_str(p, "expected ");
    p = parser_put_str(p, what);
    p = parser_put_str(p, ", found ");
    p = parser_put_str(p, TOK_NAME[ps->toks[ps->pos].kind]);
    *p = 0;
    set_err(ps, s.line, s.col, ps->err_buf);
}

/* "operator '<op>' in constant initializer" (ast.md §8). */
void err_const_op(Parser *ps, Span span, const char *op)
{
    char *p = ps->err_buf;
    p = parser_put_str(p, "operator '");
    p = parser_put_str(p, op);
    p = parser_put_str(p, "' in constant initializer");
    *p = 0;
    set_err(ps, span.line, span.col, ps->err_buf);
}

void err_arena(Parser *ps)
{
    err_at_cur(ps, "AST arena exhausted");
}

void err_count(Parser *ps)
{
    err_at_cur(ps, "internal: list length mismatch");
}

void err_lex(Parser *ps)
{
    /* The lexer's first error is final (lexer.h); carry it into the parser
       state unchanged. err_msg is static text or lx.err_buf, both stable. */
    set_err(ps, ps->lx.err_line, ps->lx.err_col, ps->lx.err_msg);
}

/* ---- token cursor ---- */
u8 cur_kind(Parser *ps)
{
    return ps->toks[ps->pos].kind;
}

Token *cur_tok(Parser *ps)
{
    return &ps->toks[ps->pos];
}

u8 peek_kind(Parser *ps)
{
    u32 i = ps->pos + 1;
    if (i >= ps->ntoks)
        i = ps->ntoks - 1;   /* clamp: EOF repeats */
    return ps->toks[i].kind;
}

void adv(Parser *ps)
{
    if (ps->pos + 1 < ps->ntoks)
        ps->pos++;
}

int expect(Parser *ps, u8 kind, const char *what)
{
    if (cur_kind(ps) == kind) {
        adv(ps);
        return 1;
    }
    err_expected(ps, what);
    return 0;
}

int expect_ident(Parser *ps, Slice *out, const char *what)
{
    if (cur_kind(ps) == TK_IDENT) {
        *out = ps->toks[ps->pos].v.name;
        adv(ps);
        return 1;
    }
    err_expected(ps, what);
    return 0;
}

/* ---- allocation helpers (every failure sets the sticky error) ---- */
void *ast_alloc(Parser *ps, u64 size)
{
    void *p = arena_alloc(&ps->ast_arena, size);
    if (!p)
        err_arena(ps);
    return p;
}

void zero_mem(void *p, u64 n)
{
    u8 *b = (u8 *)p;
    while (n)
        b[--n] = 0;
}

Expr *expr_alloc(Parser *ps)
{
    return (Expr *)ast_alloc(ps, sizeof(Expr));
}

Expr *expr_list_alloc(Parser *ps, u32 n)
{
    return (Expr *)ast_alloc(ps, (u64)n * sizeof(Expr));
}

Type *type_alloc(Parser *ps)
{
    return (Type *)ast_alloc(ps, sizeof(Type));
}

/* Fill the scalar head of a node and zero the rest: every node is fully
   initialized at creation, including padding (docs/ast.md §1). */
void expr_fill(Expr *e, u8 kind, u8 op, u8 int_of, Span span)
{
    zero_mem(e, sizeof *e);
    e->kind = kind;
    e->op = op;
    e->int_of = int_of;
    e->pad = 0;
    e->span = span;
}

void stmt_fill(Stmt *s, u8 kind, u8 mut, Span span)
{
    zero_mem(s, sizeof *s);
    s->kind = kind;
    s->mut = mut;
    s->pad = 0;
    s->span = span;
}
