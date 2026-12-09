/* main.c — pomeha compiler entry point.
   Two commands, one per run (pipeline order lexer, parser, semantic,
   codegen, architecture.md §1; CLI per architecture.md §2: --target NAME,
   input paths, -o PATH, all required, no defaults):

     build/pomeha --dump-ast FILE.pomeha
     build/pomeha --target uefi FILE.pomeha -o IMAGE.efi
     build/pomeha --target linux FILE.pomeha -o EXE

   --dump-ast (T9/T11): lex+parse a given .pomeha file, run the sema stage
   after parsing and print a readable AST dump of the checked program.
   Flag name and dump format are this file's choice, documented here:

   Dump format: one line per node, children indented two spaces per level.
   Every node line ends with @line:col, the node's start span (docs/ast.md
   §2; the file index is omitted — the command parses a single file, so it
   is always 0). Types print inline as written: u8, *u8, **u8, [4]u8,
   [2][3]u8, *[4]u8. List-bearing nodes print their count on the node line
   and their children below. Parens, whitespace and comments leave no
   trace; a parenthesized expression prints as its inner expression.

   --target uefi|linux (T13/T15): after a clean sema run, run the codegen
   stage on the target descriptor (codegen_init/codegen_run) and serialize
   the image with pe_write (uefi, PE32+) or elf_write (linux, ELF64 SysV),
   per the entry-stub contract fn main() -> i32 (docs/backend.md §6/§7).
   Both writers serialize in memory only; the output file is written here
   (codegen.h). Only these two targets exist (backend.md §6, §7); any
   other --target name is an error, and compilation has no default target
   (architecture.md §4). One input file until source.c lands
   (architecture.md §2). The diagnostic format is architecture.md §3,
   printed here until diag.c lands: a failed run exits 1 and prints
   nothing on stdout; each stage prints its one sticky first error, and
   codegen/writer failures carry no source position (codegen.h), so their
   location is omitted. Success prints nothing; the image is written only
   after every stage succeeded (§1). AST dump mode is unchanged. Reading
   the input is source.c's job in the full pipeline (architecture.md §2);
   until that file exists the read and the output write happen here. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "parser.h"
#include "sema.h"
#include "codegen.h"

static const char *const PRIM_NAME[9] = {
    "bool", "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64",
};

static const char *const UNARY_NAME[5] = { "-", "~", "!", "*", "&" };

static const char *const BINARY_NAME[16] = {
    "+", "-", "*", "/", "%", "<<", ">>",
    "<", "<=", ">", ">=", "==", "!=",
    "&", "|", "^",
};

/* Read the whole file into one buffer; the caller frees it (the buffer
   stays alive for the whole run: name Slices point into it). */
static u8 *read_file(const char *path, u32 *len_out, int *toolarge_out)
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

static const char *name_of(Slice s, const u8 *src)
{
    return (const char *)src + s.off;   /* printed with %.*s, not NUL-terminated */
}

static void indent(int depth)
{
    int i;
    for (i = 0; i < depth; i++)
        fputs("  ", stdout);
}

/* Largest type text: parser.h caps nesting at PARSER_MAX_NEST per construct,
   so a type is at most 128 array levels of 22 characters plus 128 stars per
   level; the buffer holds that, and every append is bounded anyway. */
#define TYPE_BUF 32768u

static void type_cat(char *buf, const char *s)
{
    size_t n = strlen(buf), k = strlen(s);
    if (n + k + 1 > TYPE_BUF) {          /* explicit truncation, never an overrun */
        if (n + 4 <= TYPE_BUF) strcpy(buf + n, "...");
        return;
    }
    memcpy(buf + n, s, k + 1);
}

/* Type as written: u8, *u8, **u8, [4]u8, [2][3]u8, *[4]u8. */
static void print_type(const Type *t, char *buf)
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

static void dump_expr(const Expr *e, const u8 *src, int depth);
static void dump_stmt(const Stmt *s, const u8 *src, int depth);

static void dump_block(const Block *b, const u8 *src, int depth)
{
    u32 i;
    indent(depth);
    printf("block nstmts=%u\n", b->nstmts);
    for (i = 0; i < b->nstmts; i++)
        dump_stmt(&b->stmts[i], src, depth + 1);
}

static void dump_stmt(const Stmt *s, const u8 *src, int depth)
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

static void dump_expr(const Expr *e, const u8 *src, int depth)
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

static void dump_decl(const Decl *d, const u8 *src, int depth)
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

static void dump_program(const Program *p, const u8 *src)
{
    u32 i;
    printf("program ndecls=%u\n", p->ndecls);
    for (i = 0; i < p->ndecls; i++)
        dump_decl(&p->decls[i], src, 1);
}

static int cmd_dump_ast(const char *path)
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

/* Target image writer: pe_write for uefi, elf_write for linux; identical
   signatures (codegen.h), both serialize in memory only, so the whole
   build path below is shared and only the descriptor and writer differ. */
typedef int (*ImageWriter)(Codegen *cg, u8 **image, u64 *size,
                           const char **err_msg);

/* T13/T15: --target build — parse, sema, codegen on the given target
   descriptor, then the target writer (pe_write for uefi, elf_write for
   linux); the image file write is this file's IO (codegen.h: the writers
   do no file IO). Same single-error exit-1 path as the dump command. */
static int cmd_build(const char *path, const char *outpath, const Target *tgt,
                     ImageWriter writer)
{
    u8 *src;
    u32 len;
    int toolarge;
    Parser ps;
    Sema sm;
    Codegen cg;
    const Program *prog;
    u8 *image;
    u64 size;
    const char *err_msg;
    FILE *f;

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
    codegen_init(&cg, prog, tgt, src);
    /* stage 4 consumes the sema layout-fact rows (backend.md §2) */
    codegen_set_sema(sm.stbl, sm.nstbl);
    if (codegen_run(&cg)) {
        fprintf(stderr, "error: %s\n", cg.err_msg);
        free(src);
        return 1;
    }
    if (writer(&cg, &image, &size, &err_msg)) {
        fprintf(stderr, "error: %s\n", err_msg);
        free(src);
        return 1;
    }
    f = fopen(outpath, "wb");
    if (!f) {
        fprintf(stderr, "error: cannot write %s\n", outpath);
        free(src);
        return 1;
    }
    if (fwrite(image, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        fprintf(stderr, "error: cannot write %s\n", outpath);
        free(src);
        return 1;
    }
    if (fclose(f) != 0) {
        fprintf(stderr, "error: cannot write %s\n", outpath);
        free(src);
        return 1;
    }
    free(src);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--dump-ast") == 0)
        return cmd_dump_ast(argv[2]);
    if (argc == 6 && strcmp(argv[1], "--target") == 0 &&
        strcmp(argv[4], "-o") == 0) {
        if (strcmp(argv[2], "uefi") == 0)
            return cmd_build(argv[3], argv[5], &target_uefi, pe_write);
        if (strcmp(argv[2], "linux") == 0)
            return cmd_build(argv[3], argv[5], &target_linux, elf_write);
        fprintf(stderr, "error: unknown target '%s'\n", argv[2]);
        return 1;
    }
    fprintf(stderr, "usage: pomeha --dump-ast FILE.pomeha\n");
    fprintf(stderr, "       pomeha --target uefi FILE.pomeha -o IMAGE.efi\n");
    fprintf(stderr, "       pomeha --target linux FILE.pomeha -o EXE\n");
    return 1;
}
