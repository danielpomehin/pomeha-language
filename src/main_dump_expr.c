/* main: dump_expr, dump_decl, dump_program, cmd_dump_ast. */

#include "main_priv.h"

void dump_expr(const Expr *e, const u8 *src, int depth)
{
    indent(depth);
    switch (e->kind) {
    case EX_INT_LIT:
        printf("int %llu%s @%u:%u\n", (unsigned long long)e->u.int_val,
               e->int_of ? " (mod 2^64)" : "", e->span.line, e->span.col);
        return;
    case EX_BOOL_LIT:
        printf("bool %s @%u:%u\n", e->u.bool_val ? "true" : "false",
               e->span.line, e->span.col);
        return;
    case EX_IDENT:
        printf("ident %.*s @%u:%u\n", (int)e->u.name.len,
               name_of(e->u.name, src), e->span.line, e->span.col);
        return;
    case EX_ARRAY_LIT: {
        u32 i;
        printf("array nelems=%u @%u:%u\n", e->u.arr.nelems,
               e->span.line, e->span.col);
        for (i = 0; i < e->u.arr.nelems; i++)
            dump_expr(&e->u.arr.elems[i], src, depth + 1);
        return;
    }
    case EX_INDEX:
        printf("index @%u:%u\n", e->span.line, e->span.col);
        indent(depth + 1);
        printf("base\n");
        dump_expr(e->u.idx.base, src, depth + 2);
        indent(depth + 1);
        printf("index\n");
        dump_expr(e->u.idx.index, src, depth + 2);
        return;
    case EX_CALL: {
        u32 i;
        printf("call nargs=%u @%u:%u\n", e->u.call.nargs,
               e->span.line, e->span.col);
        indent(depth + 1);
        printf("callee\n");
        dump_expr(e->u.call.callee, src, depth + 2);
        for (i = 0; i < e->u.call.nargs; i++)
            dump_expr(&e->u.call.args[i], src, depth + 1);
        return;
    }
    case EX_UNARY:
        printf("unary %s @%u:%u\n", UNARY_NAME[e->op],
               e->span.line, e->span.col);
        dump_expr(e->u.un.operand, src, depth + 1);
        return;
    case EX_BINARY:
        printf("binary %s @%u:%u\n", BINARY_NAME[e->op],
               e->span.line, e->span.col);
        dump_expr(e->u.bin.lhs, src, depth + 1);
        dump_expr(e->u.bin.rhs, src, depth + 1);
        return;
    case EX_CAST: {
        char ty[TYPE_BUF];
        ty[0] = 0;
        print_type(e->u.cast.ty, ty);
        printf("cast %s @%u:%u\n", ty, e->span.line, e->span.col);
        dump_expr(e->u.cast.operand, src, depth + 1);
        return;
    }
    }
}

void dump_decl(const Decl *d, const u8 *src, int depth)
{
    indent(depth);
    if (d->kind == DE_FN) {
        u32 i;
        char ty[TYPE_BUF];
        printf("fn %.*s @%u:%u\n", (int)d->u.fn.name.len,
               name_of(d->u.fn.name, src), d->span.line, d->span.col);
        for (i = 0; i < d->u.fn.nparams; i++) {
            ty[0] = 0;
            print_type(d->u.fn.params[i].ty, ty);
            indent(depth + 1);
            printf("param %.*s: %s\n", (int)d->u.fn.params[i].name.len,
                   name_of(d->u.fn.params[i].name, src), ty);
        }
        ty[0] = 0;
        indent(depth + 1);
        if (d->u.fn.ret) {
            print_type(d->u.fn.ret, ty);
            printf("ret %s\n", ty);
        } else {
            printf("ret none\n");
        }
        indent(depth + 1);
        printf("body\n");
        dump_block(d->u.fn.body, src, depth + 2);
    } else {
        char ty[TYPE_BUF];
        ty[0] = 0;
        print_type(d->u.let.ty, ty);
        printf("let %s%.*s: %s @%u:%u\n", d->mut ? "mut " : "",
               (int)d->u.let.name.len, name_of(d->u.let.name, src), ty,
               d->span.line, d->span.col);
        indent(depth + 1);
        printf("init\n");
        dump_expr(d->u.let.init, src, depth + 2);
    }
}

void dump_program(const Program *p, const u8 *src)
{
    u32 i;
    printf("program ndecls=%u\n", p->ndecls);
    for (i = 0; i < p->ndecls; i++)
        dump_decl(&p->decls[i], src, 1);
}

int cmd_dump_ast(const char *path)
{
    u8 *src;
    u32 len;
    int toolarge;
    Parser ps;
    Sema sm;
    const Program *prog;

    src = read_file(path, &len, &toolarge);
    if (!src) {
        if (toolarge)
            fprintf(stderr, "error: %s: file larger than 2^32-1 bytes\n", path);
        else
            fprintf(stderr, "error: cannot read %s\n", path);
        return 1;
    }
    parser_init(&ps, 0, src, len);
    prog = parser_run(&ps);
    if (!prog) {
        fprintf(stderr, "%s:%u:%u: error: %s\n", path, ps.err_line,
                ps.err_col, ps.err_msg);
        free(src);
        return 1;
    }
    sema_init(&sm, src);
    if (sema_run(&sm, prog)) {
        fprintf(stderr, "%s:%u:%u: error: %s\n", path, sm.err_line,
                sm.err_col, sm.err_msg);
        free(src);
        return 1;
    }
    dump_program(prog, src);
    free(src);
    return 0;
}
