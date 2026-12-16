/* parser: parse_fn_decl, parse_global_let, parse_struct_or_union_decl. */

#include "parser_priv.h"

/* ---- declarations (docs/syntax.md §6.1, §5, §12.2) ---- */
/* function_definition = "fn" identifier "(" [ parameter_list ] ")"
                         [ return_clause ] block
   the 'fn builtin' form (docs/syntax.md §6.4) takes the reserved word
   'builtin' before the name and ends with ';' — no body; the word is
   never valid as a name, so two identifiers in a row after 'fn'
   identify the form */
void parse_fn_decl(Parser *ps, Decl *d)
{
    Span span = cur_tok(ps)->span;
    Slice name;
    u32 lp;
    u32 nparams = 0;
    Param *params = NULL;
    Type *ret = NULL;
    Block *body;
    u8 is_builtin = 0;

    adv(ps);
    /* the reserved word is accepted exactly once, here: it sits between
       'fn' and the name, so an identifier followed by another identifier
       means the first one was 'builtin'; a second 'builtin' reaches
       expect_ident and fails there, on the existing reserved-word path */
    if (cur_kind(ps) == TK_IDENT && peek_kind(ps) == TK_IDENT) {
        is_builtin = 1;
        adv(ps);
    }
    if (!expect_ident(ps, &name, "identifier after 'fn'"))
        return;
    lp = ps->pos;
    if (!expect(ps, TK_LPAREN, "'('"))
        return;
    if (cur_kind(ps) != TK_RPAREN) {
        u32 n = count_list(ps, lp, TK_COMMA) + 1;
        u32 i = 0;
        params = (Param *)ast_alloc(ps, (u64)n * sizeof(Param));
        if (!params)
            return;
        while (!ps->err && cur_kind(ps) != TK_RPAREN) {
            Param *p;
            if (i == n) {
                err_count(ps);
                return;
            }
            /* parameter = identifier ":" type */
            p = &params[i];
            if (!expect_ident(ps, &p->name, "identifier"))
                return;
            if (!expect(ps, TK_COLON, "':'"))
                return;
            p->ty = parse_type(ps);
            if (ps->err)
                return;
            i++;
            if (cur_kind(ps) == TK_COMMA) {
                adv(ps);
                if (cur_kind(ps) == TK_RPAREN) {   /* no trailing comma */
                    err_expected(ps, "identifier");
                    return;
                }
            } else {
                break;
            }
        }
        if (ps->err)
            return;
        nparams = i;
    }
    if (!expect(ps, TK_RPAREN, "')'"))
        return;
    if (cur_kind(ps) == TK_ARROW) {
        adv(ps);
        ret = parse_type(ps);
        if (ps->err)
            return;
    }
    if (is_builtin) {
        /* the builtin form ends with ';' and takes no body; a '{' is
           reported at its own position through the standard funnel */
        if (cur_kind(ps) == TK_LBRACE) {
            err_at_cur(ps, "a builtin declaration takes no body");
            return;
        }
        if (!expect(ps, TK_SEMI, "';'"))
            return;
        body = NULL;
    } else {
        body = parse_block(ps);
        if (ps->err)
            return;
    }
    decl_fill(d, (u8)DE_FN, 0, 0, span);
    d->u.fn.name = name;
    d->u.fn.ret = ret;
    d->u.fn.params = params;
    d->u.fn.nparams = nparams;
    d->u.fn.pad = 0;
    d->u.fn.body = body;
    /* decl_fill zeroes byte 3 through the former pad alias; the written
       form sets the flag here (T76) */
    d->is_builtin = is_builtin;
}

/* global_let = "let" [ "mut" ] identifier ":" type "=" const_initializer
   ";" (docs/syntax.md §12.2); the initializer is restricted per §6.3. */
void parse_global_let(Parser *ps, Decl *d)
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
    check_const_init(ps, init);
    if (ps->err)
        return;
    if (!expect(ps, TK_SEMI, "';'"))
        return;
    decl_fill(d, (u8)DE_LET, mut, 0, span);
    d->u.let.name = name;
    d->u.let.ty = ty;
    d->u.let.init = init;
}

/* struct_decl / union_decl = ("struct" | "union") identifier "{" field_list
   "}" with field_list = field { "," field }, at least one field, no
   trailing comma (docs/syntax.md §4.6, §4.7, §12.2). The union is a
   DE_STRUCT with is_union set from the leading keyword (docs/ast.md §7.1);
   the member list shares the struct field path, so the empty form and a
   trailing comma fail exactly as they do for structs. Duplicate names,
   recursive layouts and value rules are checker rules (sema); the grammar
   accepts their shapes. */
void parse_struct_or_union_decl(Parser *ps, Decl *d, u8 is_union)
{
    Span span = cur_tok(ps)->span;
    Slice name;
    u32 lb;
    u32 nfields = 0;
    Field *fields = NULL;

    adv(ps);
    if (!expect_ident(ps, &name,
                      is_union ? "identifier after 'union'"
                               : "identifier after 'struct'"))
        return;
    lb = ps->pos;
    if (!expect(ps, TK_LBRACE, "'{'"))
        return;
    {
        u32 n = count_list(ps, lb, TK_COMMA) + 1;
        u32 i = 0;
        fields = (Field *)ast_alloc(ps, (u64)n * sizeof(Field));
        if (!fields)
            return;
        for (;;) {
            Field *f;
            if (i == n) {
                err_count(ps);
                return;
            }
            /* field = identifier ":" type (docs/ast.md §7); a trailing
               comma makes the next field name required */
            f = &fields[i];
            if (!expect_ident(ps, &f->name, "field name"))
                return;
            if (!expect(ps, TK_COLON, "':'"))
                return;
            f->ty = parse_type(ps);
            if (ps->err)
                return;
            i++;
            if (cur_kind(ps) == TK_COMMA)
                adv(ps);
            else
                break;
        }
        nfields = i;
    }
    if (!expect(ps, TK_RBRACE, "'}'"))
        return;
    decl_fill(d, (u8)DE_STRUCT, 0, is_union, span);
    d->u.strct.name = name;
    d->u.strct.fields = fields;
    d->u.strct.nfields = nfields;
    d->u.strct.pad = 0;
}
