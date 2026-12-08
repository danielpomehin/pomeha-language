/* parser.c — pomeha stage 2: token stream -> syntax tree (architecture.md
   §1–§2). Implements the full v0.4 grammar of docs/syntax.md §12.2 (size_of
   §8.8 included) as plain recursive descent (§12.3: each rule maps to one
   function; the §8.1 ladder is encoded by nesting EX_BINARY with op tags).
   Builds the docs/ast.md (T6, revised by T21, T26 and T38) node layouts in
   the static AST arena.

   Memory: every sibling list is one arena bump (ast.md §5, §1). Counts are
   known before each list is allocated: parameters, arguments and elements
   are counted by a balanced-delimiter scan over the token array, statements
   of a block by the same scan at relative brace depth 1, top-level items by
   scanning for 'fn'/'let' at brace depth 0. Delimiters are always balanced
   and properly nested in any token stream (no strings, no block comments),
   so the scans are exact; on malformed input the parse stops at its first
   error before a list can overflow, and a defensive count guard turns any
   mismatch into an error instead of memory corruption. Expression trees are
   built bottom-up into caller slots: re-rooting moves the current root into
   a child (live) and reuses the slot for the new node, so no dead nodes are
   allocated anywhere.

   Errors: the first error — lexical or syntactic — is recorded in the
   parser state and stops the run (sticky, consistent with the lexer;
   fail-fast per architecture.md §3). ast.md routes all diagnostics through
   diag.h, which does not exist yet; until it lands the parser records the
   diagnostic in its state (position + message) and main.c prints it in the
   architecture.md §3 format and exits nonzero. */

#include <stddef.h>   /* NULL: freestanding header, like stdint.h in lexer.h */

#include "parser.h"

/* Static arena blocks: one owner per block, reserved address space only
   (docs/ast.md §10.1). The token block is the stage-1 token arena of
   ast.md §3.3/§10.2, filled here from lexer_next until source.c lands; the
   AST block holds Program and every node. */
static _Alignas(8) u8 token_mem[TOKEN_ARENA_BYTES];
static _Alignas(8) u8 ast_mem[AST_ARENA_BYTES];

void *arena_alloc(Arena *a, u64 size)
{
    u64 n = (size + 7) & ~(u64)7;   /* every allocation 8-aligned, ast.md §10.1 */
    u8 *p;
    if (a->used + n > a->cap)
        return NULL;   /* caller reports through its first-error path */
    p = a->base + a->used;
    a->used += n;
    return p;
}

void arena_reset(Arena *a)
{
    a->used = 0;   /* bulk free is the only free (docs/ast.md §10.2) */
}

/* ---- names and messages ---- */

/* One name per TokenKind, in the fixed order of lexer.h, for error
   messages ("expected X, found Y"). */
static const char * const TOK_NAME[TK_EOF + 1] = {
    /* keywords */
    "'as'", "'break'", "'continue'", "'else'", "'false'", "'fn'",
    "'if'", "'let'", "'mut'", "'return'", "'struct'", "'true'", "'union'",
    "'while'",
    /* primitive type names */
    "'bool'", "'i8'", "'i16'", "'i32'", "'i64'",
    "'u8'", "'u16'", "'u32'", "'u64'",
    /* identifier and literal */
    "identifier", "integer literal",
    /* symbols */
    "'('", "')'", "'{'", "'}'", "'['", "']'",
    "','", "';'", "':'", "'->'", "'='", "'=='", "'!='",
    "'<'", "'<='", "'>'", "'>='", "'+'", "'-'", "'*'", "'/'",
    "'%'", "'<<'", "'>>'", "'&'", "'|'", "'^'", "'~'", "'!'", "'.'",
    /* terminator */
    "end of file",
};

static const char * const UNARY_OP_NAME[5] = {
    "-", "~", "!", "*", "&",   /* U_NEG .. U_ADDR */
};

static const char * const BINARY_OP_NAME[16] = {
    "+", "-", "*", "/", "%", "<<", ">>",
    "<", "<=", ">", ">=", "==", "!=",
    "&", "|", "^",              /* B_ADD .. B_OR */
};

static char *put_str(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

/* Record the first error only (sticky): later calls change nothing. */
static void set_err(Parser *ps, u32 line, u32 col, const char *msg)
{
    if (!ps->err) {
        ps->err = 1;
        ps->err_line = line;
        ps->err_col = col;
        ps->err_msg = msg;
    }
}

static void err_at_cur(Parser *ps, const char *msg)
{
    Span s = ps->toks[ps->pos].span;
    set_err(ps, s.line, s.col, msg);
}

/* Depth limits (parser.h PARSER_MAX_NEST / PARSER_MAX_CHAIN). */
static int nest_enter(Parser *ps)
{
    if (ps->nest >= PARSER_MAX_NEST) {
        err_at_cur(ps, "nesting too deep (limit 128)");
        return 0;
    }
    ps->nest++;
    return 1;
}

static int chain_step(Parser *ps, u32 *chain)
{
    if (++*chain > PARSER_MAX_CHAIN) {
        err_at_cur(ps, "expression chain too long (limit 128)");
        return 0;
    }
    return 1;
}

/* "expected <what>, found <token>" at the current token. */
static void err_expected(Parser *ps, const char *what)
{
    char *p;
    Span s;
    if (ps->err)
        return;
    s = ps->toks[ps->pos].span;
    p = ps->err_buf;
    p = put_str(p, "expected ");
    p = put_str(p, what);
    p = put_str(p, ", found ");
    p = put_str(p, TOK_NAME[ps->toks[ps->pos].kind]);
    *p = 0;
    set_err(ps, s.line, s.col, ps->err_buf);
}

/* "operator '<op>' in constant initializer" (ast.md §8). */
static void err_const_op(Parser *ps, Span span, const char *op)
{
    char *p = ps->err_buf;
    p = put_str(p, "operator '");
    p = put_str(p, op);
    p = put_str(p, "' in constant initializer");
    *p = 0;
    set_err(ps, span.line, span.col, ps->err_buf);
}

static void err_arena(Parser *ps)
{
    err_at_cur(ps, "AST arena exhausted");
}

static void err_count(Parser *ps)
{
    err_at_cur(ps, "internal: list length mismatch");
}

static void err_lex(Parser *ps)
{
    /* The lexer's first error is final (lexer.h); carry it into the parser
       state unchanged. err_msg is static text or lx.err_buf, both stable. */
    set_err(ps, ps->lx.err_line, ps->lx.err_col, ps->lx.err_msg);
}

/* ---- token cursor ---- */

static u8 cur_kind(Parser *ps)
{
    return ps->toks[ps->pos].kind;
}

static Token *cur_tok(Parser *ps)
{
    return &ps->toks[ps->pos];
}

static u8 peek_kind(Parser *ps)
{
    u32 i = ps->pos + 1;
    if (i >= ps->ntoks)
        i = ps->ntoks - 1;   /* clamp: EOF repeats */
    return ps->toks[i].kind;
}

static void adv(Parser *ps)
{
    if (ps->pos + 1 < ps->ntoks)
        ps->pos++;
}

static int expect(Parser *ps, u8 kind, const char *what)
{
    if (cur_kind(ps) == kind) {
        adv(ps);
        return 1;
    }
    err_expected(ps, what);
    return 0;
}

static int expect_ident(Parser *ps, Slice *out, const char *what)
{
    if (cur_kind(ps) == TK_IDENT) {
        *out = ps->toks[ps->pos].v.name;
        adv(ps);
        return 1;
    }
    err_expected(ps, what);
    return 0;
}

/* ---- allocation helpers (every failure sets the sticky error) ---- */

static void *ast_alloc(Parser *ps, u64 size)
{
    void *p = arena_alloc(&ps->ast_arena, size);
    if (!p)
        err_arena(ps);
    return p;
}

static void zero_mem(void *p, u64 n)
{
    u8 *b = (u8 *)p;
    while (n)
        b[--n] = 0;
}

static Expr *expr_alloc(Parser *ps)
{
    return (Expr *)ast_alloc(ps, sizeof(Expr));
}

static Expr *expr_list_alloc(Parser *ps, u32 n)
{
    return (Expr *)ast_alloc(ps, (u64)n * sizeof(Expr));
}

static Type *type_alloc(Parser *ps)
{
    return (Type *)ast_alloc(ps, sizeof(Type));
}

/* Fill the scalar head of a node and zero the rest: every node is fully
   initialized at creation, including padding (docs/ast.md §1). */
static void expr_fill(Expr *e, u8 kind, u8 op, u8 int_of, Span span)
{
    zero_mem(e, sizeof *e);
    e->kind = kind;
    e->op = op;
    e->int_of = int_of;
    e->pad = 0;
    e->span = span;
}

static void stmt_fill(Stmt *s, u8 kind, u8 mut, Span span)
{
    zero_mem(s, sizeof *s);
    s->kind = kind;
    s->mut = mut;
    s->pad = 0;
    s->span = span;
}

static void decl_fill(Decl *d, u8 kind, u8 mut, u8 is_union, Span span)
{
    zero_mem(d, sizeof *d);
    d->kind = kind;
    d->mut = mut;
    d->is_union = is_union;
    d->pad = 0;
    d->span = span;
}

/* ---- list counting over the token array ----
   Delimiters are balanced and properly nested in any token stream (the
   lexical grammar has no strings and no block comments), so depth counting
   is exact. Malformed input always stops the parse at its first error
   before a count can matter. */

/* Separators at the list's own level, relative to the opening token at
   open_idx: parameters, arguments, array elements. */
static u32 count_list(Parser *ps, u32 open_idx, u8 sep)
{
    u32 n = 0;
    u32 d = 0;   /* depth beyond the list's own opener */
    u32 i;
    for (i = open_idx + 1; i < ps->ntoks; i++) {
        u8 k = ps->toks[i].kind;
        if (k == TK_LPAREN || k == TK_LBRACKET || k == TK_LBRACE) {
            d++;
        } else if (k == TK_RPAREN || k == TK_RBRACKET || k == TK_RBRACE) {
            if (d == 0)
                break;   /* the list's own closing token */
            d--;
        } else if (k == sep && d == 0) {
            n++;
        }
    }
    return n;
}

/* Statements of the block opened at brace_idx: a statement starts after
   '{', ';' or '}' while inside exactly this block (relative brace depth 1,
   no open parens or brackets). 'else' belongs to the preceding 'if'. */
static u32 count_stmts(Parser *ps, u32 brace_idx)
{
    u32 n = 0;
    u32 pd = 0, bd = 0, brd = 1;   /* the block's own brace is open */
    u8 prev = TK_LBRACE;
    u32 i;
    for (i = brace_idx + 1; i < ps->ntoks; i++) {
        u8 k = ps->toks[i].kind;
        if (pd == 0 && bd == 0 && brd == 1 &&
            (prev == TK_SEMI || prev == TK_LBRACE || prev == TK_RBRACE) &&
            k != TK_RBRACE && k != TK_ELSE)
            n++;
        if (k == TK_LPAREN) {
            pd++;
        } else if (k == TK_RPAREN) {
            if (pd)
                pd--;
        } else if (k == TK_LBRACKET) {
            bd++;
        } else if (k == TK_RBRACKET) {
            if (bd)
                bd--;
        } else if (k == TK_LBRACE) {
            brd++;
        } else if (k == TK_RBRACE) {
            if (brd == 1)
                break;   /* the block's own closing brace */
            brd--;
        }
        prev = k;
    }
    return n;
}

/* Top-level items of the whole file: 'fn', 'let', 'struct' or 'union' at
   brace depth 0. Braces exist in function bodies, struct and union
   declarations and brace literals; no 'fn'/'let'/'struct'/'union' token can
   appear inside a struct or union body (fields and members are
   "identifier ':' type") or a brace literal (field inits are expressions),
   so every such token inside braces sits at depth >= 1. */
static u32 count_decls(Parser *ps)
{
    u32 n = 0;
    u32 brd = 0;
    u32 i;
    for (i = 0; i < ps->ntoks; i++) {
        u8 k = ps->toks[i].kind;
        if (k == TK_LBRACE) {
            brd++;
        } else if (k == TK_RBRACE) {
            if (brd)
                brd--;
        } else if (brd == 0 && (k == TK_FN || k == TK_LET ||
                                k == TK_STRUCT || k == TK_UNION)) {
            n++;
        }
    }
    return n;
}

/* ---- types (docs/syntax.md §12.2: type, type_body, array_type) ---- */

static u8 prim_of(u8 kind)
{
    switch (kind) {
    case TK_T_BOOL: return (u8)PR_BOOL;
    case TK_T_I8:   return (u8)PR_I8;
    case TK_T_I16:  return (u8)PR_I16;
    case TK_T_I32:  return (u8)PR_I32;
    case TK_T_I64:  return (u8)PR_I64;
    case TK_T_U8:   return (u8)PR_U8;
    case TK_T_U16:  return (u8)PR_U16;
    case TK_T_U32:  return (u8)PR_U32;
    case TK_T_U64:  return (u8)PR_U64;
    }
    return 0;   /* unreachable: callers test the kind range first */
}

static Type *parse_type(Parser *ps)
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

/* ---- expressions (docs/syntax.md §8.1 ladder, §12.2) ---- */

static void parse_expression(Parser *ps, Expr *out);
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
static Expr *parse_args(Parser *ps, u32 lp, u32 *nargs_out);
static void parse_lvalue(Parser *ps, Expr *out);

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
static void parse_expression(Parser *ps, Expr *out)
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
static Expr *parse_args(Parser *ps, u32 lp, u32 *nargs_out)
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
static void parse_lvalue(Parser *ps, Expr *out)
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
static void check_const_init(Parser *ps, const Expr *e)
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

/* ---- statements (docs/syntax.md §7, §12.2) ---- */

static void parse_statement(Parser *ps, Stmt *out);

/* block = "{" { statement } "}": the statement list is one arena bump,
   sized by count_stmts over the block's token range. */
static Block *parse_block_body(Parser *ps)
{
    u32 lb = ps->pos;
    u32 n;
    Block *b;
    Stmt *stmts = NULL;
    u32 i = 0;

    if (!expect(ps, TK_LBRACE, "'{'"))
        return NULL;
    n = count_stmts(ps, lb);
    b = (Block *)ast_alloc(ps, sizeof(Block));
    if (!b)
        return NULL;
    b->stmts = NULL;
    b->nstmts = 0;
    b->pad = 0;
    if (n > 0) {
        stmts = (Stmt *)ast_alloc(ps, (u64)n * sizeof(Stmt));
        if (!stmts)
            return NULL;
    }
    b->stmts = stmts;
    while (!ps->err && cur_kind(ps) != TK_RBRACE &&
           cur_kind(ps) != TK_EOF && cur_kind(ps) != TK_ELSE) {
        /* 'else' terminates the loop like '}' and EOF: it can never start a
           statement, so a dangling 'else' fails in the expect('}') below. */
        if (i == n) {
            err_count(ps);
            return NULL;
        }
        parse_statement(ps, &stmts[i]);
        if (ps->err)
            return NULL;
        i++;
    }
    if (ps->err)
        return NULL;
    if (!expect(ps, TK_RBRACE, "'}'"))
        return NULL;
    b->nstmts = i;
    return b;
}

static Block *parse_block(Parser *ps)
{
    Block *b;
    if (!nest_enter(ps))
        return NULL;
    b = parse_block_body(ps);
    ps->nest--;
    return b;
}

/* let_statement = "let" [ "mut" ] identifier ":" type "=" expression ";" */
static void parse_let_stmt(Parser *ps, Stmt *out)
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
    if (!expect(ps, TK_SEMI, "';'"))
        return;
    stmt_fill(out, (u8)ST_LET, mut, span);
    out->u.let.name = name;
    out->u.let.ty = ty;
    out->u.let.init = init;
}

/* assignment = lvalue "=" expression ";". The target is built only by the
   lvalue rule (docs/ast.md §6). Span is the target's first token. */
static void parse_assign_stmt(Parser *ps, Stmt *out)
{
    Span span;
    Expr *target;
    Expr *value;

    {
        Expr *t = expr_alloc(ps);
        if (!t)
            return;
        parse_lvalue(ps, t);
        if (ps->err)
            return;
        target = t;
    }
    span = target->span;
    if (!expect(ps, TK_ASSIGN, "'='"))
        return;
    value = expr_alloc(ps);
    if (!value)
        return;
    parse_expression(ps, value);
    if (ps->err)
        return;
    if (!expect(ps, TK_SEMI, "';'"))
        return;
    stmt_fill(out, (u8)ST_ASSIGN, 0, span);
    out->u.assign.target = target;
    out->u.assign.value = value;
}

/* if_statement = "if" expression block [ "else" block ]; no else-if:
   a nested ST_IF inside the else block (docs/syntax.md §7.1). */
static void parse_if_stmt(Parser *ps, Stmt *out)
{
    Span span = cur_tok(ps)->span;
    Expr *cond;
    Block *then_blk;
    Block *else_blk = NULL;

    adv(ps);
    cond = expr_alloc(ps);
    if (!cond)
        return;
    parse_expression(ps, cond);
    if (ps->err)
        return;
    then_blk = parse_block(ps);
    if (ps->err)
        return;
    if (cur_kind(ps) == TK_ELSE) {
        adv(ps);
        else_blk = parse_block(ps);
        if (ps->err)
            return;
    }
    stmt_fill(out, (u8)ST_IF, 0, span);
    out->u.ifsel.cond = cond;
    out->u.ifsel.then_blk = then_blk;
    out->u.ifsel.else_blk = else_blk;
}

static void parse_while_stmt(Parser *ps, Stmt *out)
{
    Span span = cur_tok(ps)->span;
    Expr *cond;
    Block *body;

    adv(ps);
    cond = expr_alloc(ps);
    if (!cond)
        return;
    parse_expression(ps, cond);
    if (ps->err)
        return;
    body = parse_block(ps);
    if (ps->err)
        return;
    stmt_fill(out, (u8)ST_WHILE, 0, span);
    out->u.wh.cond = cond;
    out->u.wh.body = body;
}

/* return_statement = "return" [ expression ] ";" (docs/syntax.md §6.2) */
static void parse_return_stmt(Parser *ps, Stmt *out)
{
    Span span = cur_tok(ps)->span;
    Expr *value = NULL;

    adv(ps);
    if (cur_kind(ps) != TK_SEMI) {
        value = expr_alloc(ps);
        if (!value)
            return;
        parse_expression(ps, value);
        if (ps->err)
            return;
    }
    if (!expect(ps, TK_SEMI, "';'"))
        return;
    stmt_fill(out, (u8)ST_RETURN, 0, span);
    out->u.ret.value = value;
}

/* call_statement = identifier "(" [ argument_list ] ")" ";": the callee is
   a bare identifier (docs/ast.md §6). Dispatch guarantees the '('; the
   check stays explicit. */
static void parse_call_stmt(Parser *ps, Stmt *out)
{
    Span span = cur_tok(ps)->span;
    Slice name;
    u32 lp;
    u32 nargs = 0;
    Expr *args;

    if (!expect_ident(ps, &name, "identifier"))
        return;
    lp = ps->pos;
    if (!expect(ps, TK_LPAREN, "'('"))
        return;
    args = parse_args(ps, lp, &nargs);
    if (ps->err)
        return;
    if (!expect(ps, TK_SEMI, "';'"))
        return;
    stmt_fill(out, (u8)ST_CALL, 0, span);
    out->u.call.name = name;
    out->u.call.args = args;
    out->u.call.nargs = nargs;
    out->u.call.pad = 0;
}

/* statement dispatch on one lookahead token (docs/syntax.md §12.3): the six
   statement keywords start their statements; an identifier followed by '('
   is a call statement; an identifier followed by anything else, or a
   leading '*' or '(', starts an assignment; anything else is an error. */
static void parse_statement(Parser *ps, Stmt *out)
{
    switch (cur_kind(ps)) {
    case TK_LET:
        parse_let_stmt(ps, out);
        return;
    case TK_IF:
        parse_if_stmt(ps, out);
        return;
    case TK_WHILE:
        parse_while_stmt(ps, out);
        return;
    case TK_RETURN:
        parse_return_stmt(ps, out);
        return;
    case TK_BREAK: {
        Span span = cur_tok(ps)->span;
        adv(ps);
        if (!expect(ps, TK_SEMI, "';'"))
            return;
        stmt_fill(out, (u8)ST_BREAK, 0, span);
        return;
    }
    case TK_CONTINUE: {
        Span span = cur_tok(ps)->span;
        adv(ps);
        if (!expect(ps, TK_SEMI, "';'"))
            return;
        stmt_fill(out, (u8)ST_CONTINUE, 0, span);
        return;
    }
    case TK_IDENT:
        if (peek_kind(ps) == TK_LPAREN) {
            parse_call_stmt(ps, out);
        } else {
            parse_assign_stmt(ps, out);
        }
        return;
    case TK_STAR:
    case TK_LPAREN:
        parse_assign_stmt(ps, out);
        return;
    default:
        err_expected(ps, "statement");
        return;
    }
}

/* ---- declarations (docs/syntax.md §6.1, §5, §12.2) ---- */

/* function_definition = "fn" identifier "(" [ parameter_list ] ")"
                         [ return_clause ] block */
static void parse_fn_decl(Parser *ps, Decl *d)
{
    Span span = cur_tok(ps)->span;
    Slice name;
    u32 lp;
    u32 nparams = 0;
    Param *params = NULL;
    Type *ret = NULL;
    Block *body;

    adv(ps);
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
    body = parse_block(ps);
    if (ps->err)
        return;
    decl_fill(d, (u8)DE_FN, 0, 0, span);
    d->u.fn.name = name;
    d->u.fn.ret = ret;
    d->u.fn.params = params;
    d->u.fn.nparams = nparams;
    d->u.fn.pad = 0;
    d->u.fn.body = body;
}

/* global_let = "let" [ "mut" ] identifier ":" type "=" const_initializer
   ";" (docs/syntax.md §12.2); the initializer is restricted per §6.3. */
static void parse_global_let(Parser *ps, Decl *d)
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
static void parse_struct_or_union_decl(Parser *ps, Decl *d, u8 is_union)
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

/* program = { top_level_item }: one flat declaration list in source order
   (docs/ast.md §7). One run parses one file (see Parser in parser.h). */
static void parse_program(Parser *ps)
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
