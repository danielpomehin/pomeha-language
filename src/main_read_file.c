/* main: read_file, name_of, indent, type_cat, print_type, dump_block, dump_stmt. */

#include "main_priv.h"

/* Read the whole file into one buffer; the caller frees it (the buffer
   stays alive for the whole run: name Slices point into it). */
u8 *read_file(const char *path, u32 *len_out, int *toolarge_out)
{
    FILE *f = fopen(path, "rb");
    long sz;
    u8 *buf;

    *len_out = 0;
    *toolarge_out = 0;
    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    if ((unsigned long)sz > 0xFFFFFFFFuL) {
        /* One source file is at most 2^32-1 bytes (docs/ast.md §2). */
        fclose(f);
        *toolarge_out = 1;
        return NULL;
    }
    buf = (u8 *)malloc(sz > 0 ? (size_t)sz : 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    if (sz > 0 && fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *len_out = (u32)sz;
    return buf;
}

const char *name_of(Slice s, const u8 *src)
{
    return (const char *)src + s.off;   /* printed with %.*s, not NUL-terminated */
}

void indent(int depth)
{
    int i;
    for (i = 0; i < depth; i++)
        fputs("  ", stdout);
}

void type_cat(char *buf, const char *s)
{
    size_t n = strlen(buf), k = strlen(s);
    if (n + k + 1 > TYPE_BUF) {          /* explicit truncation, never an overrun */
        if (n + 4 <= TYPE_BUF) strcpy(buf + n, "...");
        return;
    }
    memcpy(buf + n, s, k + 1);
}

/* Type as written: u8, *u8, **u8, [4]u8, [2][3]u8, *[4]u8. */
void print_type(const Type *t, char *buf)
{
    if (t->kind == TY_PRIM) {
        type_cat(buf, PRIM_NAME[t->prim]);
    } else if (t->kind == TY_PTR) {
        type_cat(buf, "*");
        print_type(t->u.inner, buf);
    } else {
        char len[32];
        snprintf(len, sizeof len, "[%llu]", (unsigned long long)t->u.arr.len);
        type_cat(buf, len);
        print_type(t->u.arr.elem, buf);
    }
}

void dump_block(const Block *b, const u8 *src, int depth)
{
    u32 i;
    indent(depth);
    printf("block nstmts=%u\n", b->nstmts);
    for (i = 0; i < b->nstmts; i++)
        dump_stmt(&b->stmts[i], src, depth + 1);
}

void dump_stmt(const Stmt *s, const u8 *src, int depth)
{
    indent(depth);
    switch (s->kind) {
    case ST_LET: {
        char ty[TYPE_BUF];
        ty[0] = 0;
        print_type(s->u.let.ty, ty);
        printf("let %s%.*s: %s @%u:%u\n", s->mut ? "mut " : "",
               (int)s->u.let.name.len, name_of(s->u.let.name, src), ty,
               s->span.line, s->span.col);
        indent(depth + 1);
        printf("init\n");
        dump_expr(s->u.let.init, src, depth + 2);
        return;
    }
    case ST_ASSIGN:
        printf("assign @%u:%u\n", s->span.line, s->span.col);
        indent(depth + 1);
        printf("target\n");
        dump_expr(s->u.assign.target, src, depth + 2);
        indent(depth + 1);
        printf("value\n");
        dump_expr(s->u.assign.value, src, depth + 2);
        return;
    case ST_IF:
        printf("if @%u:%u\n", s->span.line, s->span.col);
        indent(depth + 1);
        printf("cond\n");
        dump_expr(s->u.ifsel.cond, src, depth + 2);
        indent(depth + 1);
        printf("then\n");
        dump_block(s->u.ifsel.then_blk, src, depth + 2);
        if (s->u.ifsel.else_blk) {
            indent(depth + 1);
            printf("else\n");
            dump_block(s->u.ifsel.else_blk, src, depth + 2);
        }
        return;
    case ST_WHILE:
        printf("while @%u:%u\n", s->span.line, s->span.col);
        indent(depth + 1);
        printf("cond\n");
        dump_expr(s->u.wh.cond, src, depth + 2);
        indent(depth + 1);
        printf("body\n");
        dump_block(s->u.wh.body, src, depth + 2);
        return;
    case ST_RETURN:
        printf("return @%u:%u\n", s->span.line, s->span.col);
        if (s->u.ret.value) {
            indent(depth + 1);
            printf("value\n");
            dump_expr(s->u.ret.value, src, depth + 2);
        }
        return;
    case ST_BREAK:
        printf("break @%u:%u\n", s->span.line, s->span.col);
        return;
    case ST_CONTINUE:
        printf("continue @%u:%u\n", s->span.line, s->span.col);
        return;
    case ST_CALL: {
        u32 i;
        printf("call %.*s nargs=%u @%u:%u\n",
               (int)s->u.call.name.len, name_of(s->u.call.name, src),
               s->u.call.nargs, s->span.line, s->span.col);
        for (i = 0; i < s->u.call.nargs; i++)
            dump_expr(&s->u.call.args[i], src, depth + 1);
        return;
    }
    }
}
