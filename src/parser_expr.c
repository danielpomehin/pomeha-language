/* parser_expr.c — pomeha stage 2, the type grammar and the expression
   ladder (docs/syntax.md v0.4 §8, precedence per §8.1).

   parse_type parses the type syntax (primitives, pointers, arrays, named
   composites). The binary ladder is a fixed level chain from bitwise-or
   down to multiplicative, each level left-associative through
   parse_binary_level; unary and postfix wrap it, calls collect arguments
   through parse_args, and parse_primary produces the leaf forms
   (literals, identifiers, parenthesized, array and struct literals).
   size_of(T) (§8.8) is parsed as a primary and keeps the type operand in
   EX_SIZE_OF. parse_lvalue pins the lvalue rule (identifier, indexing,
   field access), check_const_init validates the const-initializer
   subset. Spans and the sticky first-error model follow parser.h. */
#include <stddef.h>   /* NULL: freestanding header, no library functions */
#include "parser.h"
#include "parser_internal.h"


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


static void parse_bitwise_or(Parser *ps, Expr *out);


static void parse_bitwise_xor(Parser *ps, Expr *out);


static void parse_bitwise_and(Parser *ps, Expr *out);


static void parse_equality(Parser *ps, Expr *out);


static void parse_relational(Parser *ps, Expr *out);


static void parse_shift(Parser *ps, Expr *out);


static void parse_additive(Parser *ps, Expr *out);


static void parse_multiplicative(Parser *ps, Expr *out);


static void parse_cast(Parser *ps, Expr *out);


static void parse_unary(Parser *ps, Expr *out);


static void parse_postfix(Parser *ps, Expr *out);


static void parse_primary(Parser *ps, Expr *out);


static void parse_array_literal(Parser *ps, Expr *out);


static void parse_struct_literal(Parser *ps, Expr *out);


static int is_size_of_name(Parser *ps, Slice name);


static void parse_size_of(Parser *ps, Expr *out);



/* One level of the §8.1 ladder, left-associative (docs/syntax.md §12.2:
   bitwise_or = bitwise_xor { "|" bitwise_xor } and so on). The first
   operand is parsed into out; each accepted operator re-roots: the current
   root moves into a fresh live child and out becomes the EX_BINARY. The
   node span is the START of the construct: the span of its first token
   (docs/ast.md §2), which is the left operand's span. */
static void parse_binary_level(Parser *ps, Expr *out,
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



static void parse_bitwise_or(Parser *ps, Expr *out)
{
    static const u8 KINDS[1] = { TK_PIPE };
    static const u8 OPS[1] = { B_OR };
    parse_binary_level(ps, out, KINDS, OPS, 1, parse_bitwise_xor);
}



static void parse_bitwise_xor(Parser *ps, Expr *out)
{
    static const u8 KINDS[1] = { TK_CARET };
    static const u8 OPS[1] = { B_XOR };
    parse_binary_level(ps, out, KINDS, OPS, 1, parse_bitwise_and);
}



static void parse_bitwise_and(Parser *ps, Expr *out)
{
    static const u8 KINDS[1] = { TK_AMP };
    static const u8 OPS[1] = { B_AND };
    parse_binary_level(ps, out, KINDS, OPS, 1, parse_equality);
}



static void parse_equality(Parser *ps, Expr *out)
{
    static const u8 KINDS[2] = { TK_EQ, TK_NE };
    static const u8 OPS[2] = { B_EQ, B_NE };
    parse_binary_level(ps, out, KINDS, OPS, 2, parse_relational);
}



static void parse_relational(Parser *ps, Expr *out)
{
    static const u8 KINDS[4] = { TK_LT, TK_LE, TK_GT, TK_GE };
    static const u8 OPS[4] = { B_LT, B_LE, B_GT, B_GE };
    parse_binary_level(ps, out, KINDS, OPS, 4, parse_shift);
}



static void parse_shift(Parser *ps, Expr *out)
{
    static const u8 KINDS[2] = { TK_SHL, TK_SHR };
    static const u8 OPS[2] = { B_SHL, B_SHR };
    parse_binary_level(ps, out, KINDS, OPS, 2, parse_additive);
}



static void parse_additive(Parser *ps, Expr *out)
{
    static const u8 KINDS[2] = { TK_PLUS, TK_MINUS };
    static const u8 OPS[2] = { B_ADD, B_SUB };
    parse_binary_level(ps, out, KINDS, OPS, 2, parse_multiplicative);
}



static void parse_multiplicative(Parser *ps, Expr *out)
{
    static const u8 KINDS[3] = { TK_STAR, TK_SLASH, TK_PERCENT };
    static const u8 OPS[3] = { B_MUL, B_DIV, B_MOD };
    parse_binary_level(ps, out, KINDS, OPS, 3, parse_cast);
}



/* cast = unary { "as" type }: binds tighter than every binary operator and
   looser than prefix unary (docs/syntax.md §8.1); chains left. */
static void parse_cast(Parser *ps, Expr *out)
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
static void parse_unary(Parser *ps, Expr *out)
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
static void parse_postfix(Parser *ps, Expr *out)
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



/* primary = identifier | integer_literal | boolean_literal | array_literal
           | struct_literal | parenthesized, plus the size_of form of §8.8
           (size_of(T): the reserved name followed by '(' — any other use of
           the name stays an ordinary EX_IDENT for the checker, docs/syntax.md
           §8.8 Name class). Parenthesized leaves no node:
           the inner expression is built directly into out, so its span is
           the inner expression's first token (docs/ast.md §1, §9). */
static void parse_primary(Parser *ps, Expr *out)
{
    Token *t = cur_tok(ps);
    switch (t->kind) {
    case TK_IDENT:
        if (is_size_of_name(ps, t->v.name) && peek_kind(ps) == TK_LPAREN) {
            parse_size_of(ps, out);
            return;
        }
        expr_fill(out, (u8)EX_IDENT, 0, 0, t->span);
        out->u.name = t->v.name;
        adv(ps);
        return;
    case TK_INT_LIT:
        expr_fill(out, (u8)EX_INT_LIT, 0, t->int_of, t->span);
        out->u.int_val = t->v.int_val;
        adv(ps);
        return;
    case TK_TRUE:
        expr_fill(out, (u8)EX_BOOL_LIT, 0, 0, t->span);
        out->u.bool_val = 1;
        adv(ps);
        return;
    case TK_FALSE:
        expr_fill(out, (u8)EX_BOOL_LIT, 0, 0, t->span);
        out->u.bool_val = 0;
        adv(ps);
        return;
    case TK_LBRACKET:
        parse_array_literal(ps, out);
        return;
    case TK_LBRACE:
        parse_struct_literal(ps, out);
        return;
    case TK_LPAREN:
        adv(ps);
        parse_expression(ps, out);
        if (ps->err)
            return;
        expect(ps, TK_RPAREN, "')'");
        return;
    default:
        err_expected(ps, "expression");
        return;
    }
}



/* array_literal = "[" expression { "," expression } "]": at least one
   element. The '[' leaves a node; its span is the '[' token. */
static void parse_array_literal(Parser *ps, Expr *out)
{
    Token *lb = cur_tok(ps);
    u32 lb_idx = ps->pos;
    u32 n;
    u32 i;
    Expr *elems;

    adv(ps);
    if (cur_kind(ps) == TK_RBRACKET) {
        err_expected(ps, "expression");
        return;
    }
    n = count_list(ps, lb_idx, TK_COMMA) + 1;
    elems = expr_list_alloc(ps, n);
    if (!elems)
        return;
    i = 0;
    while (!ps->err) {
        if (i == n) {
            err_count(ps);
            return;
        }
        parse_expression(ps, &elems[i]);
        if (ps->err)
            return;
        i++;
        if (cur_kind(ps) == TK_COMMA)
            adv(ps);
        else
            break;
    }
    if (ps->err)
        return;
    if (!expect(ps, TK_RBRACKET, "']'"))
        return;
    expr_fill(out, (u8)EX_ARRAY_LIT, 0, 0, lb->span);
    out->u.arr.elems = elems;
    out->u.arr.nelems = n;
    out->u.arr.pad = 0;
}



/* struct_literal = "{" [ field_init { "," field_init } ] "}": zero or more
   entries, each "identifier ":" expression" (docs/syntax.md §4.6, §4.7).
   One rule serves both readings: the type of the literal comes from the
   position's expected type, exactly like an array literal; for a union it
   is exactly one named member (docs/ast.md §5). Entries are stored as
   written, not as enforced: the empty form and the union counts (0, above
   1) parse and are rejected by the checker. The '{' leaves the node; its
   span is the '{'. */
static void parse_struct_literal(Parser *ps, Expr *out)
{
    Token *lb = cur_tok(ps);
    u32 lb_idx = ps->pos;
    u32 n;
    u32 i;
    FieldInit *inits;

    adv(ps);
    if (cur_kind(ps) == TK_RBRACE) {
        adv(ps);   /* the empty literal consumes its '}' like a filled one */
        expr_fill(out, (u8)EX_STRUCT_LIT, 0, 0, lb->span);
        out->u.slit.inits = NULL;
        out->u.slit.ninits = 0;
        out->u.slit.pad = 0;
        return;
    }
    n = count_list(ps, lb_idx, TK_COMMA) + 1;
    inits = (FieldInit *)ast_alloc(ps, (u64)n * sizeof(FieldInit));
    if (!inits)
        return;
    i = 0;
    while (!ps->err) {
        if (i == n) {
            err_count(ps);
            return;
        }
        if (!expect_ident(ps, &inits[i].name, "field name"))
            return;
        if (!expect(ps, TK_COLON, "':'"))
            return;
        inits[i].val = expr_alloc(ps);
        if (!inits[i].val)
            return;
        parse_expression(ps, inits[i].val);
        if (ps->err)
            return;
        i++;
        if (cur_kind(ps) == TK_COMMA)
            adv(ps);
        else
            break;
    }
    if (ps->err)
        return;
    if (!expect(ps, TK_RBRACE, "'}'"))
        return;
    expr_fill(out, (u8)EX_STRUCT_LIT, 0, 0, lb->span);
    out->u.slit.inits = inits;
    out->u.slit.ninits = n;
    out->u.slit.pad = 0;
}



/* The reserved construct name of §8.8: 'size_of' is not a keyword (§3.3 is
   unchanged) and lexes as a plain TK_IDENT, so the construct is recognized
   in expression position by this exact name followed by '('. The name stays
   reserved: every other use of it — declaration names, the call statement,
   a bare read, a field selector — parses as ordinary identifier material
   and is rejected by the checker (docs/syntax.md §8.8 Name class). */
static int is_size_of_name(Parser *ps, Slice name)
{
    static const char NAME[] = "size_of";
    u32 i;
    if (name.len != 7)
        return 0;
    for (i = 0; i < 7; i++) {
        if (ps->src[name.off + i] != (u8)NAME[i])
            return 0;
    }
    return 1;
}



/* size_of(T) — compile-time byte size of a type (docs/syntax.md §8.8): the
   name, then '(', then exactly one type, then ')'. The operand is parsed by
   the same type rule as after ':', '->' and 'as' (§12.3): an identifier
   names a struct or union type, never a variable or parameter, and the ')'
   must follow the one type directly — size_of() and size_of(A, B) are
   syntax errors here ("the argument list is exactly one type"), as is an
   operand that cannot start a type (size_of(0)). The form is a primary
   (§8.1 level 1): its span is the 'size_of' token, and postfix suffixes may
   chain over it (checker rejections, §12.3). The node stores the operand
   type only — no resolved size: sema resolves and validates the operand
   type, codegen folds the byte size from the AST layout via its existing cg
   layout helpers (docs/ast.md §5). */
static void parse_size_of(Parser *ps, Expr *out)
{
    Span span = cur_tok(ps)->span;
    Type *ty;

    adv(ps);   /* the 'size_of' name */
    if (!expect(ps, TK_LPAREN, "'('"))
        return;
    ty = parse_type(ps);
    if (ps->err)
        return;
    if (!expect(ps, TK_RPAREN, "')'"))
        return;
    expr_fill(out, (u8)EX_SIZE_OF, 0, 0, span);
    out->u.size_of.ty = ty;
}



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
