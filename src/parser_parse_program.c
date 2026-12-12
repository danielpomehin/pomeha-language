/* parser: parse_program, parser_init, parser_run. */

#include "parser_priv.h"

/* program = { top_level_item }: one flat declaration list in source order
   (docs/ast.md §7). One run parses one file (see Parser in parser.h). */
void parse_program(Parser *ps)
{
    u32 n = count_decls(ps);
    Program *prog;
    Decl *decls = NULL;
    u32 i = 0;

    prog = (Program *)ast_alloc(ps, sizeof(Program));
    if (!prog)
        return;
    prog->decls = NULL;
    prog->ndecls = 0;
    prog->pad = 0;
    ps->prog = prog;
    if (n > 0) {
        decls = (Decl *)ast_alloc(ps, (u64)n * sizeof(Decl));
        if (!decls)
            return;
    }
    prog->decls = decls;
    while (!ps->err && cur_kind(ps) != TK_EOF) {
        /* The count guard sits inside the branches: only the
           fn/let/struct/union paths write decls[i], so any other token
           reaches the dispatch error ("expected 'fn', 'let', 'struct' or 'union'")
           instead of a count mismatch. */
        if (cur_kind(ps) == TK_FN) {
            if (i == n) {
                err_count(ps);
                return;
            }
            parse_fn_decl(ps, &decls[i]);
            if (ps->err)
                return;
            i++;
        } else if (cur_kind(ps) == TK_LET) {
            if (i == n) {
                err_count(ps);
                return;
            }
            parse_global_let(ps, &decls[i]);
            if (ps->err)
                return;
            i++;
        } else if (cur_kind(ps) == TK_STRUCT) {
            if (i == n) {
                err_count(ps);
                return;
            }
            parse_struct_or_union_decl(ps, &decls[i], 0);
            if (ps->err)
                return;
            i++;
        } else if (cur_kind(ps) == TK_UNION) {
            if (i == n) {
                err_count(ps);
                return;
            }
            parse_struct_or_union_decl(ps, &decls[i], 1);
            if (ps->err)
                return;
            i++;
        } else {
            err_expected(ps, "'fn', 'let', 'struct' or 'union'");
            return;
        }
    }
    prog->ndecls = i;
}

/* ---- entry points ---- */
void parser_init(Parser *ps, u32 file, const u8 *src, u32 len)
{
    ps->src = src;
    ps->len = len;
    ps->file = file;
    ps->toks = NULL;
    ps->ntoks = 0;
    ps->pos = 0;
    ps->nest = 0;
    ps->prog = NULL;
    ps->err = 0;
    ps->err_line = 0;
    ps->err_col = 0;
    ps->err_msg = NULL;
    ps->err_buf[0] = 0;
    /* The previous run's Program dies here: the bulk reset is the only
       free, and a new run owns both arenas (docs/ast.md §10.2). */
    ps->tok_arena.base = token_mem;
    ps->tok_arena.cap = TOKEN_ARENA_BYTES;
    ps->tok_arena.used = 0;
    ps->ast_arena.base = ast_mem;
    ps->ast_arena.cap = AST_ARENA_BYTES;
    ps->ast_arena.used = 0;
}

const Program *parser_run(Parser *ps)
{
    u32 count = 0;
    u32 i;

    if (ps->err)
        return NULL;   /* sticky: the first error is final, no recovery */

    /* Fill the token array (ast.md §3.3): pass 1 counts tokens so the
       arena bump is exact, pass 2 re-runs the deterministic lexer and
       fills. A lexical error is the parser's first error. */
    lexer_init(&ps->lx, ps->file, ps->src, ps->len);
    for (;;) {
        Token t;
        if (lexer_next(&ps->lx, &t)) {
            err_lex(ps);
            return NULL;
        }
        count++;
        if (t.kind == TK_EOF)
            break;
    }
    ps->toks = (Token *)arena_alloc(&ps->tok_arena, (u64)count * sizeof(Token));
    if (!ps->toks) {
        set_err(ps, ps->lx.line, ps->lx.col, "token arena exhausted");
        return NULL;
    }
    lexer_init(&ps->lx, ps->file, ps->src, ps->len);
    i = 0;
    for (;;) {
        if (lexer_next(&ps->lx, &ps->toks[i])) {
            err_lex(ps);
            return NULL;
        }
        if (ps->toks[i].kind == TK_EOF)
            break;
        i++;
    }
    ps->ntoks = count;
    ps->pos = 0;
    ps->prog = NULL;

    parse_program(ps);
    if (ps->err)
        return NULL;

    /* The token arena is reset as the parser's last action of stage 2 on
       the success path (docs/ast.md §10.2, §11). */
    arena_reset(&ps->tok_arena);
    ps->toks = NULL;
    ps->ntoks = 0;
    ps->pos = 0;
    return ps->prog;
}
