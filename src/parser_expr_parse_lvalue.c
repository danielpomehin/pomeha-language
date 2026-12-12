/* parser_expr: parse_lvalue, check_const_init. */

#include "parser_expr_priv.h"

/* lvalue = "*" lvalue | lvalue_base { index_suffix | field_suffix };
   lvalue_base = identifier | "(" lvalue ")". Builds the same node kinds as
   expressions (ast.md §6: the target is an EX_IDENT, a U_DEREF chain, or an
   EX_INDEX / EX_FIELD chain over those); parenthesized lvalue bases leave no
   node. Field targets assign the FIELD, never the whole struct or union. */
void parse_lvalue(Parser *ps, Expr *out)
{
    u32 chain = 0;
    if (cur_kind(ps) == TK_STAR) {
        Token *op_tok = cur_tok(ps);
        Expr *operand;
        adv(ps);
        operand = expr_alloc(ps);
        if (!operand)
            return;
        if (!nest_enter(ps))
            return;
        parse_lvalue(ps, operand);
        ps->nest--;
        if (ps->err)
            return;
        expr_fill(out, (u8)EX_UNARY, (u8)U_DEREF, 0, op_tok->span);
        out->u.un.operand = operand;
        return;
    }

    if (cur_kind(ps) == TK_IDENT) {
        Token *t = cur_tok(ps);
        expr_fill(out, (u8)EX_IDENT, 0, 0, t->span);
        out->u.name = t->v.name;
        adv(ps);
    } else if (cur_kind(ps) == TK_LPAREN) {
        adv(ps);
        if (!nest_enter(ps))
            return;
        parse_lvalue(ps, out);
        ps->nest--;
        if (ps->err)
            return;
        if (!expect(ps, TK_RPAREN, "')'"))
            return;
    } else {
        err_expected(ps, "assignment target");
        return;
    }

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
        } else {
            return;
        }
    }
}

/* ---- constant initializer subset (docs/syntax.md §6.3, §12.2;
   docs/ast.md §8). The initializer is parsed as an ordinary expression and
   then restricted: only literals, unary - and ~, the binary operators
   + - * / % << >> & | ^, 'as' casts, array literals (nested) and struct or
   union literals whose every entry value is itself constant (nested). No
   identifiers, calls, size_of forms (§8.8: §6.3 is closed, globals cannot
   use it), indexing, field access, deref or address-of; the
   comparisons and '!' are not const operators either. The parser rejects
   the rest here. */
void check_const_init(Parser *ps, const Expr *e)
{
    static const u8 OPS[10] = { B_ADD, B_SUB, B_MUL, B_DIV, B_MOD,
                                B_SHL, B_SHR, B_AND, B_XOR, B_OR };
    u32 i;
    u32 j;

    if (!e || ps->err)
        return;
    switch (e->kind) {
    case EX_INT_LIT:
    case EX_BOOL_LIT:
    case EX_CAST:
        if (e->kind == EX_CAST)
            check_const_init(ps, e->u.cast.operand);
        return;
    case EX_IDENT:
        set_err(ps, e->span.line, e->span.col, "identifier in constant initializer");
        return;
    case EX_CALL:
        set_err(ps, e->span.line, e->span.col, "call in constant initializer");
        return;
    case EX_SIZE_OF:
        set_err(ps, e->span.line, e->span.col,
                "size_of in constant initializer");
        return;
    case EX_INDEX:
        set_err(ps, e->span.line, e->span.col, "index in constant initializer");
        return;
    case EX_FIELD:
        set_err(ps, e->span.line, e->span.col,
                "field access in constant initializer");
        return;
    case EX_STRUCT_LIT:
        for (i = 0; i < e->u.slit.ninits; i++)
            check_const_init(ps, e->u.slit.inits[i].val);
        return;
    case EX_ARRAY_LIT:
        for (i = 0; i < e->u.arr.nelems; i++)
            check_const_init(ps, &e->u.arr.elems[i]);
        return;
    case EX_UNARY:
        if (e->op == U_NEG || e->op == U_BNOT) {
            check_const_init(ps, e->u.un.operand);
            return;
        }
        err_const_op(ps, e->span, UNARY_OP_NAME[e->op]);
        return;
    case EX_BINARY:
        for (j = 0; j < 10; j++) {
            if (e->op == OPS[j]) {
                check_const_init(ps, e->u.bin.lhs);
                check_const_init(ps, e->u.bin.rhs);
                return;
            }
        }
        err_const_op(ps, e->span, BINARY_OP_NAME[e->op]);
        return;
    }
}
