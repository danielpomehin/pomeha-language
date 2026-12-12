/* parser_expr: parse_cast, parse_unary, parse_postfix, parse_args. */

#include "parser_expr_priv.h"

/* cast = unary { "as" type }: binds tighter than every binary operator and
   looser than prefix unary (docs/syntax.md §8.1); chains left. */
void parse_cast(Parser *ps, Expr *out)
{
    u32 chain = 0;
    parse_unary(ps, out);
    if (ps->err)
        return;
    while (cur_kind(ps) == TK_AS) {
        Type *ty;
        Expr *operand;
        if (!chain_step(ps, &chain))
            return;
        adv(ps);
        ty = parse_type(ps);
        if (ps->err)
            return;
        operand = expr_alloc(ps);
        if (!operand)
            return;
        *operand = *out;
        expr_fill(out, (u8)EX_CAST, 0, 0, operand->span);
        out->u.cast.ty = ty;
        out->u.cast.operand = operand;
    }
}

/* unary = unary_operator unary | postfix (right-recursive; chains of
   prefixes nest, e.g. **p, &*p, - -1). Span is the operator token. */
void parse_unary(Parser *ps, Expr *out)
{
    u8 k = cur_kind(ps);
    u8 op;
    Token *op_tok;
    Expr *operand;

    if (k != TK_MINUS && k != TK_TILDE && k != TK_BANG &&
        k != TK_STAR && k != TK_AMP) {
        parse_postfix(ps, out);
        return;
    }
    op = (k == TK_MINUS) ? (u8)U_NEG :
         (k == TK_TILDE) ? (u8)U_BNOT :
         (k == TK_BANG)  ? (u8)U_NOT :
         (k == TK_STAR)  ? (u8)U_DEREF : (u8)U_ADDR;
    op_tok = cur_tok(ps);
    adv(ps);
    operand = expr_alloc(ps);
    if (!operand)
        return;
    if (!nest_enter(ps))
        return;
    parse_unary(ps, operand);
    ps->nest--;
    if (ps->err)
        return;
    expr_fill(out, (u8)EX_UNARY, op, 0, op_tok->span);
    out->u.un.operand = operand;
}

/* postfix = primary { index_suffix | call_suffix | field_suffix }; chains
   interleave (f(x)(y), f(x)[i], a[i][j], s.a[i].b, (*p).x). EX_CALL.callee,
   EX_INDEX.base and EX_FIELD.base are full expressions; the grammar accepts
   forms the checker rejects (docs/ast.md §5). A field suffix spans its base
   (the same START rule as EX_INDEX, docs/ast.md §2). */
void parse_postfix(Parser *ps, Expr *out)
{
    u32 chain = 0;
    parse_primary(ps, out);
    if (ps->err)
        return;
    for (;;) {
        u8 k = cur_kind(ps);
        if ((k == TK_LBRACKET || k == TK_DOT || k == TK_LPAREN) &&
            !chain_step(ps, &chain))
            return;
        if (k == TK_LBRACKET) {
            Expr *index;
            Expr *base;
            adv(ps);
            index = expr_alloc(ps);
            if (!index)
                return;
            parse_expression(ps, index);
            if (ps->err)
                return;
            if (!expect(ps, TK_RBRACKET, "']'"))
                return;
            base = expr_alloc(ps);
            if (!base)
                return;
            *base = *out;
            expr_fill(out, (u8)EX_INDEX, 0, 0, base->span);
            out->u.idx.base = base;
            out->u.idx.index = index;
        } else if (k == TK_DOT) {
            Slice name;
            Expr *base;
            adv(ps);
            if (!expect_ident(ps, &name, "field name"))
                return;
            base = expr_alloc(ps);
            if (!base)
                return;
            *base = *out;
            expr_fill(out, (u8)EX_FIELD, 0, 0, base->span);
            out->u.fld.base = base;
            out->u.fld.name = name;
        } else if (k == TK_LPAREN) {
            u32 lp = ps->pos;
            u32 nargs = 0;
            Expr *args;
            Expr *callee;
            adv(ps);
            args = parse_args(ps, lp, &nargs);
            if (ps->err)
                return;
            callee = expr_alloc(ps);
            if (!callee)
                return;
            *callee = *out;
            expr_fill(out, (u8)EX_CALL, 0, 0, callee->span);
            out->u.call.callee = callee;
            out->u.call.args = args;
            out->u.call.nargs = nargs;
            out->u.call.pad = 0;
        } else {
            return;
        }
    }
}

/* argument_list over the '(' at lp; empty list when ')' follows. */
Expr *parse_args(Parser *ps, u32 lp, u32 *nargs_out)
{
    u32 n;
    u32 i;
    Expr *args;

    if (cur_kind(ps) == TK_RPAREN) {
        adv(ps);   /* the empty list consumes its ')' like the filled one */
        *nargs_out = 0;
        return NULL;
    }
    n = count_list(ps, lp, TK_COMMA) + 1;
    args = expr_list_alloc(ps, n);
    if (!args)
        return NULL;
    i = 0;
    while (!ps->err) {
        if (i == n) {
            err_count(ps);
            return NULL;
        }
        parse_expression(ps, &args[i]);
        if (ps->err)
            return NULL;
        i++;
        if (cur_kind(ps) == TK_COMMA)
            adv(ps);
        else
            break;
    }
    if (ps->err)
        return NULL;
    if (!expect(ps, TK_RPAREN, "')'"))
        return NULL;
    *nargs_out = n;
    return args;
}
