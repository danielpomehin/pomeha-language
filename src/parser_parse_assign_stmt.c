/* parser: parse_assign_stmt, parse_if_stmt, parse_while_stmt, parse_return_stmt, parse_call_stmt, parse_statement. */

#include "parser_priv.h"

/* assignment = lvalue "=" expression ";". The target is built only by the
   lvalue rule (docs/ast.md §6). Span is the target's first token. */
void parse_assign_stmt(Parser *ps, Stmt *out)
{
    Span span;
    Expr *target;
    Expr *value;

    {
        Expr *t = expr_alloc(ps);
        if (!t)
            return;
        parse_lvalue(ps, t);
        if (ps->err)
            return;
        target = t;
    }
    span = target->span;
    if (!expect(ps, TK_ASSIGN, "'='"))
        return;
    value = expr_alloc(ps);
    if (!value)
        return;
    parse_expression(ps, value);
    if (ps->err)
        return;
    if (!expect(ps, TK_SEMI, "';'"))
        return;
    stmt_fill(out, (u8)ST_ASSIGN, 0, span);
    out->u.assign.target = target;
    out->u.assign.value = value;
}

/* if_statement = "if" expression block [ "else" block ]; no else-if:
   a nested ST_IF inside the else block (docs/syntax.md §7.1). */
void parse_if_stmt(Parser *ps, Stmt *out)
{
    Span span = cur_tok(ps)->span;
    Expr *cond;
    Block *then_blk;
    Block *else_blk = NULL;

    adv(ps);
    cond = expr_alloc(ps);
    if (!cond)
        return;
    parse_expression(ps, cond);
    if (ps->err)
        return;
    then_blk = parse_block(ps);
    if (ps->err)
        return;
    if (cur_kind(ps) == TK_ELSE) {
        adv(ps);
        else_blk = parse_block(ps);
        if (ps->err)
            return;
    }
    stmt_fill(out, (u8)ST_IF, 0, span);
    out->u.ifsel.cond = cond;
    out->u.ifsel.then_blk = then_blk;
    out->u.ifsel.else_blk = else_blk;
}

void parse_while_stmt(Parser *ps, Stmt *out)
{
    Span span = cur_tok(ps)->span;
    Expr *cond;
    Block *body;

    adv(ps);
    cond = expr_alloc(ps);
    if (!cond)
        return;
    parse_expression(ps, cond);
    if (ps->err)
        return;
    body = parse_block(ps);
    if (ps->err)
        return;
    stmt_fill(out, (u8)ST_WHILE, 0, span);
    out->u.wh.cond = cond;
    out->u.wh.body = body;
}

/* return_statement = "return" [ expression ] ";" (docs/syntax.md §6.2) */
void parse_return_stmt(Parser *ps, Stmt *out)
{
    Span span = cur_tok(ps)->span;
    Expr *value = NULL;

    adv(ps);
    if (cur_kind(ps) != TK_SEMI) {
        value = expr_alloc(ps);
        if (!value)
            return;
        parse_expression(ps, value);
        if (ps->err)
            return;
    }
    if (!expect(ps, TK_SEMI, "';'"))
        return;
    stmt_fill(out, (u8)ST_RETURN, 0, span);
    out->u.ret.value = value;
}

/* call_statement = identifier "(" [ argument_list ] ")" ";": the callee is
   a bare identifier (docs/ast.md §6). Dispatch guarantees the '('; the
   check stays explicit. */
void parse_call_stmt(Parser *ps, Stmt *out)
{
    Span span = cur_tok(ps)->span;
    Slice name;
    u32 lp;
    u32 nargs = 0;
    Expr *args;

    if (!expect_ident(ps, &name, "identifier"))
        return;
    lp = ps->pos;
    if (!expect(ps, TK_LPAREN, "'('"))
        return;
    args = parse_args(ps, lp, &nargs);
    if (ps->err)
        return;
    if (!expect(ps, TK_SEMI, "';'"))
        return;
    stmt_fill(out, (u8)ST_CALL, 0, span);
    out->u.call.name = name;
    out->u.call.args = args;
    out->u.call.nargs = nargs;
    out->u.call.pad = 0;
}

/* statement dispatch on one lookahead token (docs/syntax.md §12.3): the six
   statement keywords start their statements; an identifier followed by '('
   is a call statement; an identifier followed by anything else, or a
   leading '*' or '(', starts an assignment; anything else is an error. */
void parse_statement(Parser *ps, Stmt *out)
{
    switch (cur_kind(ps)) {
    case TK_LET:
        parse_let_stmt(ps, out);
        return;
    case TK_IF:
        parse_if_stmt(ps, out);
        return;
    case TK_WHILE:
        parse_while_stmt(ps, out);
        return;
    case TK_RETURN:
        parse_return_stmt(ps, out);
        return;
    case TK_BREAK: {
        Span span = cur_tok(ps)->span;
        adv(ps);
        if (!expect(ps, TK_SEMI, "';'"))
            return;
        stmt_fill(out, (u8)ST_BREAK, 0, span);
        return;
    }
    case TK_CONTINUE: {
        Span span = cur_tok(ps)->span;
        adv(ps);
        if (!expect(ps, TK_SEMI, "';'"))
            return;
        stmt_fill(out, (u8)ST_CONTINUE, 0, span);
        return;
    }
    case TK_IDENT:
        if (peek_kind(ps) == TK_LPAREN) {
            parse_call_stmt(ps, out);
        } else {
            parse_assign_stmt(ps, out);
        }
        return;
    case TK_STAR:
    case TK_LPAREN:
        parse_assign_stmt(ps, out);
        return;
    default:
        err_expected(ps, "statement");
        return;
    }
}
