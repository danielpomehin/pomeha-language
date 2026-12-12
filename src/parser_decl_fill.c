/* parser: decl_fill, count_list, count_stmts, count_decls, prim_of, parse_block_body, parse_block, parse_let_stmt. */

#include "parser_priv.h"

void decl_fill(Decl *d, u8 kind, u8 mut, u8 is_union, Span span)
{
    zero_mem(d, sizeof *d);
    d->kind = kind;
    d->mut = mut;
    d->is_union = is_union;
    d->pad = 0;
    d->span = span;
}

/* ---- list counting over the token array ----
   Delimiters are balanced and properly nested in any token stream (the
   lexical grammar has no strings and no block comments), so depth counting
   is exact. Malformed input always stops the parse at its first error
   before a count can matter. */
/* Separators at the list's own level, relative to the opening token at
   open_idx: parameters, arguments, array elements. */
u32 count_list(Parser *ps, u32 open_idx, u8 sep)
{
    u32 n = 0;
    u32 d = 0;   /* depth beyond the list's own opener */
    u32 i;
    for (i = open_idx + 1; i < ps->ntoks; i++) {
        u8 k = ps->toks[i].kind;
        if (k == TK_LPAREN || k == TK_LBRACKET || k == TK_LBRACE) {
            d++;
        } else if (k == TK_RPAREN || k == TK_RBRACKET || k == TK_RBRACE) {
            if (d == 0)
                break;   /* the list's own closing token */
            d--;
        } else if (k == sep && d == 0) {
            n++;
        }
    }
    return n;
}

/* Statements of the block opened at brace_idx: a statement starts after
   '{', ';' or '}' while inside exactly this block (relative brace depth 1,
   no open parens or brackets). 'else' belongs to the preceding 'if'. */
u32 count_stmts(Parser *ps, u32 brace_idx)
{
    u32 n = 0;
    u32 pd = 0, bd = 0, brd = 1;   /* the block's own brace is open */
    u8 prev = TK_LBRACE;
    u32 i;
    for (i = brace_idx + 1; i < ps->ntoks; i++) {
        u8 k = ps->toks[i].kind;
        if (pd == 0 && bd == 0 && brd == 1 &&
            (prev == TK_SEMI || prev == TK_LBRACE || prev == TK_RBRACE) &&
            k != TK_RBRACE && k != TK_ELSE)
            n++;
        if (k == TK_LPAREN) {
            pd++;
        } else if (k == TK_RPAREN) {
            if (pd)
                pd--;
        } else if (k == TK_LBRACKET) {
            bd++;
        } else if (k == TK_RBRACKET) {
            if (bd)
                bd--;
        } else if (k == TK_LBRACE) {
            brd++;
        } else if (k == TK_RBRACE) {
            if (brd == 1)
                break;   /* the block's own closing brace */
            brd--;
        }
        prev = k;
    }
    return n;
}

/* Top-level items of the whole file: 'fn', 'let', 'struct' or 'union' at
   brace depth 0. Braces exist in function bodies, struct and union
   declarations and brace literals; no 'fn'/'let'/'struct'/'union' token can
   appear inside a struct or union body (fields and members are
   "identifier ':' type") or a brace literal (field inits are expressions),
   so every such token inside braces sits at depth >= 1. */
u32 count_decls(Parser *ps)
{
    u32 n = 0;
    u32 brd = 0;
    u32 i;
    for (i = 0; i < ps->ntoks; i++) {
        u8 k = ps->toks[i].kind;
        if (k == TK_LBRACE) {
            brd++;
        } else if (k == TK_RBRACE) {
            if (brd)
                brd--;
        } else if (brd == 0 && (k == TK_FN || k == TK_LET ||
                                k == TK_STRUCT || k == TK_UNION)) {
            n++;
        }
    }
    return n;
}

/* ---- types (docs/syntax.md §12.2: type, type_body, array_type) ---- */
u8 prim_of(u8 kind)
{
    switch (kind) {
    case TK_T_BOOL: return (u8)PR_BOOL;
    case TK_T_I8:   return (u8)PR_I8;
    case TK_T_I16:  return (u8)PR_I16;
    case TK_T_I32:  return (u8)PR_I32;
    case TK_T_I64:  return (u8)PR_I64;
    case TK_T_U8:   return (u8)PR_U8;
    case TK_T_U16:  return (u8)PR_U16;
    case TK_T_U32:  return (u8)PR_U32;
    case TK_T_U64:  return (u8)PR_U64;
    }
    return 0;   /* unreachable: callers test the kind range first */
}

/* block = "{" { statement } "}": the statement list is one arena bump,
   sized by count_stmts over the block's token range. */
Block *parse_block_body(Parser *ps)
{
    u32 lb = ps->pos;
    u32 n;
    Block *b;
    Stmt *stmts = NULL;
    u32 i = 0;

    if (!expect(ps, TK_LBRACE, "'{'"))
        return NULL;
    n = count_stmts(ps, lb);
    b = (Block *)ast_alloc(ps, sizeof(Block));
    if (!b)
        return NULL;
    b->stmts = NULL;
    b->nstmts = 0;
    b->pad = 0;
    if (n > 0) {
        stmts = (Stmt *)ast_alloc(ps, (u64)n * sizeof(Stmt));
        if (!stmts)
            return NULL;
    }
    b->stmts = stmts;
    while (!ps->err && cur_kind(ps) != TK_RBRACE &&
           cur_kind(ps) != TK_EOF && cur_kind(ps) != TK_ELSE) {
        /* 'else' terminates the loop like '}' and EOF: it can never start a
           statement, so a dangling 'else' fails in the expect('}') below. */
        if (i == n) {
            err_count(ps);
            return NULL;
        }
        parse_statement(ps, &stmts[i]);
        if (ps->err)
            return NULL;
        i++;
    }
    if (ps->err)
        return NULL;
    if (!expect(ps, TK_RBRACE, "'}'"))
        return NULL;
    b->nstmts = i;
    return b;
}

Block *parse_block(Parser *ps)
{
    Block *b;
    if (!nest_enter(ps))
        return NULL;
    b = parse_block_body(ps);
    ps->nest--;
    return b;
}

/* let_statement = "let" [ "mut" ] identifier ":" type "=" expression ";" */
void parse_let_stmt(Parser *ps, Stmt *out)
{
    Span span = cur_tok(ps)->span;
    u8 mut = 0;
    Slice name;
    Type *ty;
    Expr *init;

    adv(ps);
    if (cur_kind(ps) == TK_MUT) {
        mut = 1;
        adv(ps);
    }
    if (!expect_ident(ps, &name, "identifier"))
        return;
    if (!expect(ps, TK_COLON, "':'"))
        return;
    ty = parse_type(ps);
    if (ps->err)
        return;
    if (!expect(ps, TK_ASSIGN, "'='"))
        return;
    init = expr_alloc(ps);
    if (!init)
        return;
    parse_expression(ps, init);
    if (ps->err)
        return;
    if (!expect(ps, TK_SEMI, "';'"))
        return;
    stmt_fill(out, (u8)ST_LET, mut, span);
    out->u.let.name = name;
    out->u.let.ty = ty;
    out->u.let.init = init;
}
