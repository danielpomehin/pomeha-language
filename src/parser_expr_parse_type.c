/* parser_expr: parse_type, parse_binary_level, parse_expression, parse_bitwise_or, parse_bitwise_xor, parse_bitwise_and, parse_equality, parse_relational, parse_s.... */

#include "parser_expr_priv.h"

Type *parse_type(Parser *ps)
{
    u32 stars = 0;
    Type *body;

    while (cur_kind(ps) == TK_STAR) {   /* type = { "*" } type_body */
        if (++stars > PARSER_MAX_NEST) {
            err_at_cur(ps, "nesting too deep (limit 128)");
            return NULL;
        }
        adv(ps);
    }

    body = NULL;
    if (cur_kind(ps) >= TK_T_BOOL && cur_kind(ps) <= TK_T_U64) {
        /* primitive_type_name */
        body = type_alloc(ps);
        if (!body)
            return NULL;
        body->kind = (u8)TY_PRIM;
        body->prim = prim_of(cur_kind(ps));
        body->int_of = 0;
        body->pad = 0;
        body->u.arr.len = 0;      /* union fully written: both members zero */
        body->u.arr.elem = NULL;
        adv(ps);
    } else if (cur_kind(ps) == TK_LBRACKET) {
        /* array_type = "[" integer_literal "]" type */
        u64 len;
        u8 int_of;
        Type *elem;
        adv(ps);
        if (cur_kind(ps) != TK_INT_LIT) {
            err_expected(ps, "integer literal as array length");
            return NULL;
        }
        len = ps->toks[ps->pos].v.int_val;   /* copied from the token; the
                                                length is not an expression
                                                node (docs/ast.md §4) */
        int_of = ps->toks[ps->pos].int_of;
        adv(ps);
        if (!expect(ps, TK_RBRACKET, "']'"))
            return NULL;
        if (!nest_enter(ps))
            return NULL;
        elem = parse_type(ps);
        ps->nest--;
        if (ps->err)
            return NULL;
        body = type_alloc(ps);
        if (!body)
            return NULL;
        body->kind = (u8)TY_ARRAY;
        body->prim = 0;
        body->int_of = int_of;
        body->pad = 0;
        body->u.arr.len = len;
        body->u.arr.elem = elem;
    } else if (cur_kind(ps) == TK_IDENT) {
        /* named_type: a struct or union type name (docs/syntax.md §4.6,
           §4.7). Position decides: after ':', '->' and 'as' an identifier
           is a type. */
        body = type_alloc(ps);
        if (!body)
            return NULL;
        body->kind = (u8)TY_NAMED;
        body->prim = 0;
        body->int_of = 0;
        body->pad = 0;
        body->u.name = ps->toks[ps->pos].v.name;
        adv(ps);
    } else {
        err_expected(ps, "type");
        return NULL;
    }

    /* Each '*' is one TY_PTR, outermost last (leftmost '*' binds loosest). */
    while (stars > 0) {
        Type *inner = body;
        body = type_alloc(ps);
        if (!body)
            return NULL;
        body->kind = (u8)TY_PTR;
        body->prim = 0;
        body->int_of = 0;
        body->pad = 0;
        body->u.arr.len = 0;
        body->u.arr.elem = NULL;
        body->u.inner = inner;
        stars--;
    }
    return body;
}

/* One level of the §8.1 ladder, left-associative (docs/syntax.md §12.2:
   bitwise_or = bitwise_xor { "|" bitwise_xor } and so on). The first
   operand is parsed into out; each accepted operator re-roots: the current
   root moves into a fresh live child and out becomes the EX_BINARY. The
   node span is the START of the construct: the span of its first token
   (docs/ast.md §2), which is the left operand's span. */
void parse_binary_level(Parser *ps, Expr *out,
                               const u8 *kinds, const u8 *ops, u32 nops,
                               void (*next)(Parser *, Expr *))
{
    u32 i;
    u32 chain = 0;
    next(ps, out);
    if (ps->err)
        return;
    for (;;) {
        u8 op = 0xFF;   /* not a BinaryOp value */
        Expr *rhs;
        Expr *lhs;
        for (i = 0; i < nops; i++) {
            if (cur_kind(ps) == kinds[i]) {
                op = ops[i];
                break;
            }
        }
        if (op == 0xFF)
            return;
        if (!chain_step(ps, &chain))
            return;
        adv(ps);
        rhs = expr_alloc(ps);
        if (!rhs)
            return;
        next(ps, rhs);
        if (ps->err)
            return;
        lhs = expr_alloc(ps);
        if (!lhs)
            return;
        *lhs = *out;   /* the previous root becomes the live left child */
        expr_fill(out, (u8)EX_BINARY, op, 0, lhs->span);
        out->u.bin.lhs = lhs;
        out->u.bin.rhs = rhs;
    }
}

/* expression = bitwise_or: the top of the ladder (docs/syntax.md §12.2). */
void parse_expression(Parser *ps, Expr *out)
{
    if (!nest_enter(ps))
        return;
    parse_bitwise_or(ps, out);
    ps->nest--;
}

void parse_bitwise_or(Parser *ps, Expr *out)
{
    static const u8 KINDS[1] = { TK_PIPE };
    static const u8 OPS[1] = { B_OR };
    parse_binary_level(ps, out, KINDS, OPS, 1, parse_bitwise_xor);
}

void parse_bitwise_xor(Parser *ps, Expr *out)
{
    static const u8 KINDS[1] = { TK_CARET };
    static const u8 OPS[1] = { B_XOR };
    parse_binary_level(ps, out, KINDS, OPS, 1, parse_bitwise_and);
}

void parse_bitwise_and(Parser *ps, Expr *out)
{
    static const u8 KINDS[1] = { TK_AMP };
    static const u8 OPS[1] = { B_AND };
    parse_binary_level(ps, out, KINDS, OPS, 1, parse_equality);
}

void parse_equality(Parser *ps, Expr *out)
{
    static const u8 KINDS[2] = { TK_EQ, TK_NE };
    static const u8 OPS[2] = { B_EQ, B_NE };
    parse_binary_level(ps, out, KINDS, OPS, 2, parse_relational);
}

void parse_relational(Parser *ps, Expr *out)
{
    static const u8 KINDS[4] = { TK_LT, TK_LE, TK_GT, TK_GE };
    static const u8 OPS[4] = { B_LT, B_LE, B_GT, B_GE };
    parse_binary_level(ps, out, KINDS, OPS, 4, parse_shift);
}

void parse_shift(Parser *ps, Expr *out)
{
    static const u8 KINDS[2] = { TK_SHL, TK_SHR };
    static const u8 OPS[2] = { B_SHL, B_SHR };
    parse_binary_level(ps, out, KINDS, OPS, 2, parse_additive);
}

void parse_additive(Parser *ps, Expr *out)
{
    static const u8 KINDS[2] = { TK_PLUS, TK_MINUS };
    static const u8 OPS[2] = { B_ADD, B_SUB };
    parse_binary_level(ps, out, KINDS, OPS, 2, parse_multiplicative);
}

void parse_multiplicative(Parser *ps, Expr *out)
{
    static const u8 KINDS[3] = { TK_STAR, TK_SLASH, TK_PERCENT };
    static const u8 OPS[3] = { B_MUL, B_DIV, B_MOD };
    parse_binary_level(ps, out, KINDS, OPS, 3, parse_cast);
}
