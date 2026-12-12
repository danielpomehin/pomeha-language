/* parser_expr: parse_primary, parse_array_literal, parse_struct_literal, is_size_of_name, parse_size_of. */

#include "parser_expr_priv.h"

/* primary = identifier | integer_literal | boolean_literal | array_literal
           | struct_literal | parenthesized, plus the size_of form of §8.8
           (size_of(T): the reserved name followed by '(' — any other use of
           the name stays an ordinary EX_IDENT for the checker, docs/syntax.md
           §8.8 Name class). Parenthesized leaves no node:
           the inner expression is built directly into out, so its span is
           the inner expression's first token (docs/ast.md §1, §9). */
void parse_primary(Parser *ps, Expr *out)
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
void parse_array_literal(Parser *ps, Expr *out)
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
void parse_struct_literal(Parser *ps, Expr *out)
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
int is_size_of_name(Parser *ps, Slice name)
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
void parse_size_of(Parser *ps, Expr *out)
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
