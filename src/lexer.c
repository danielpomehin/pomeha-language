/* lexer.c — pomeha stage 1: bytes -> token stream (architecture.md §1–§2).
   Recognizes every token form of docs/syntax.md v0.3 §3: whitespace,
   comments, identifiers, the 23 reserved words, integer literals
   (decimal/hex/binary) and the 30 symbols. Maximal munch (§3.6); reserved
   words are matched exactly before identifier classification. The first
   lexical error is recorded in the lexer state and stops the run: no token
   after it, no recovery. */

#include "lexer.h"

/* Reserved words: 14 keywords + 9 type names, exact match (syntax.md §3.3). */
static const struct { const char *s; u8 len; u8 kind; } RESERVED[23] = {
    {"as",       2, TK_AS},        {"break",  5, TK_BREAK},
    {"continue", 8, TK_CONTINUE},  {"else",   4, TK_ELSE},
    {"false",    5, TK_FALSE},     {"fn",     2, TK_FN},
    {"if",       2, TK_IF},        {"let",    3, TK_LET},
    {"mut",      3, TK_MUT},       {"return", 6, TK_RETURN},
    {"struct",   6, TK_STRUCT},    {"true",   4, TK_TRUE},
    {"union",    5, TK_UNION},     {"while",  5, TK_WHILE},
    {"bool",     4, TK_T_BOOL},    {"i8",     2, TK_T_I8},
    {"i16",      3, TK_T_I16},     {"i32",    3, TK_T_I32},
    {"i64",      3, TK_T_I64},     {"u8",     2, TK_T_U8},
    {"u16",      3, TK_T_U16},     {"u32",    3, TK_T_U32},
    {"u64",      3, TK_T_U64},
};

/* Kind of the reserved word matching s[0..len), or -1. */
static int reserved_lookup(const u8 *s, u32 len)
{
    u32 i;
    for (i = 0; i < 23; i++) {
        if (RESERVED[i].len == len) {
            u32 j;
            for (j = 0; j < len && (u8)RESERVED[i].s[j] == s[j]; j++) {}
            if (j == len)
                return RESERVED[i].kind;
        }
    }
    return -1;
}

static int is_ident_start(u8 c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static int is_ident_char(u8 c)
{
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

static int is_digit(u8 c)
{
    return c >= '0' && c <= '9';
}

static int is_hex_digit(u8 c)
{
    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/* Consume one byte, tracking line/column: LF advances the line, every other
   byte (tab and CR included) advances the byte column (ast.md §2). */
static void adv(Lexer *lx)
{
    u8 c = lx->src[lx->pos];
    lx->pos++;
    if (c == '\n') {
        lx->line++;
        lx->col = 1;
    } else {
        lx->col++;
    }
}

static int fail(Lexer *lx, u32 line, u32 col, const char *msg)
{
    lx->err = 1;
    lx->err_line = line;
    lx->err_col = col;
    lx->err_msg = msg;
    return 1;
}

static char *put_str(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

/* Message for a byte that cannot start any token (syntax.md §3.6); formatted
   into err_buf so no C library is called (architecture.md §2). */
static int fail_unexpected(Lexer *lx, u8 c, u32 line, u32 col)
{
    static const char HEX[] = "0123456789ABCDEF";
    char *p = lx->err_buf;
    p = put_str(p, "unexpected ");
    if (c >= 0x20 && c <= 0x7E) {
        p = put_str(p, "character '");
        *p++ = (char)c;
        *p++ = '\'';
    } else {
        p = put_str(p, "byte 0x");
        *p++ = HEX[c >> 4];
        *p++ = HEX[c & 0x0F];
    }
    *p = 0;
    return fail(lx, line, col, lx->err_buf);
}

/* acc = acc*base + d with the overflow flag of ast.md §3.2: the flag goes to
   1 when the true magnitude first exceeds u64, and the value continues
   modulo 2^64 from there. The check acc > (UINT64_MAX - d)/base is exact. */
static u64 fold(u64 acc, u64 base, u64 d, u8 *of)
{
    if (!*of && acc > (UINT64_MAX - d) / base)
        *of = 1;
    return acc * base + d;
}

static void emit(Lexer *lx, Token *tk, u8 kind, u32 line, u32 col)
{
    tk->kind = kind;
    tk->int_of = 0;
    tk->pad = 0;
    tk->span.file = lx->file;
    tk->span.line = line;
    tk->span.col = col;
    tk->v.int_val = 0;
}

void lexer_init(Lexer *lx, u32 file, const u8 *src, u32 len)
{
    lx->src = src;
    lx->len = len;
    lx->pos = 0;
    lx->file = file;
    lx->line = 1;
    lx->col = 1;
    lx->err = 0;
    lx->err_line = 0;
    lx->err_col = 0;
    lx->err_msg = 0;
    lx->err_buf[0] = 0;
}

int lexer_next(Lexer *lx, Token *tk)
{
    u32 sline, scol, soff;
    u8 c;

    if (lx->err)
        return 1;   /* stop: the first error is final, no recovery */

    /* Whitespace and comments never produce tokens (syntax.md §3.1). */
    for (;;) {
        if (lx->pos >= lx->len) {
            /* End of file: TK_EOF with span one past the last byte. */
            emit(lx, tk, (u8)TK_EOF, lx->line, lx->col);
            return 0;
        }
        c = lx->src[lx->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            adv(lx);
            continue;
        }
        if (c == '/' && lx->pos + 1 < lx->len && lx->src[lx->pos + 1] == '/') {
            adv(lx);   /* "//": contents run to the next LF or the end of file */
            adv(lx);
            while (lx->pos < lx->len && lx->src[lx->pos] != '\n')
                adv(lx);
            continue;
        }
        break;
    }

    sline = lx->line;
    scol = lx->col;
    soff = lx->pos;
    c = lx->src[lx->pos];

    /* Identifier or reserved word (syntax.md §3.2, §3.6). */
    if (is_ident_start(c)) {
        u32 len;
        int r;
        adv(lx);
        while (lx->pos < lx->len && is_ident_char(lx->src[lx->pos]))
            adv(lx);
        len = lx->pos - soff;
        r = reserved_lookup(lx->src + soff, len);
        if (r >= 0) {
            emit(lx, tk, (u8)r, sline, scol);
        } else {
            emit(lx, tk, (u8)TK_IDENT, sline, scol);
            tk->v.name.off = soff;
            tk->v.name.len = len;
        }
        return 0;
    }

    /* Integer literal, decimal/hex/binary (syntax.md §3.4): maximal munch;
       the prefixes "0x"/"0b" are lowercase and commit the token, so at least
       one digit is required after them. No magnitude limit: the token always
       forms, int_of carries the overflow (ast.md §3.2). */
    if (is_digit(c)) {
        u64 acc = 0;
        u8 of = 0;
        if (c == '0' && lx->pos + 1 < lx->len && lx->src[lx->pos + 1] == 'x') {
            adv(lx);   /* 0x */
            adv(lx);
            if (lx->pos >= lx->len || !is_hex_digit(lx->src[lx->pos]))
                return fail(lx, sline, scol,
                            "invalid hexadecimal literal: no digit after 0x");
            while (lx->pos < lx->len && is_hex_digit(lx->src[lx->pos])) {
                u8 d = lx->src[lx->pos];
                u64 v;
                if (d <= '9')
                    v = (u64)(d - '0');
                else if (d >= 'a')
                    v = (u64)(d - 'a' + 10);
                else
                    v = (u64)(d - 'A' + 10);
                acc = fold(acc, 16, v, &of);
                adv(lx);
            }
        } else if (c == '0' && lx->pos + 1 < lx->len && lx->src[lx->pos + 1] == 'b') {
            adv(lx);   /* 0b */
            adv(lx);
            if (lx->pos >= lx->len || (lx->src[lx->pos] != '0' && lx->src[lx->pos] != '1'))
                return fail(lx, sline, scol,
                            "invalid binary literal: no digit after 0b");
            while (lx->pos < lx->len &&
                   (lx->src[lx->pos] == '0' || lx->src[lx->pos] == '1')) {
                acc = fold(acc, 2, (u64)(lx->src[lx->pos] - '0'), &of);
                adv(lx);
            }
        } else {
            while (lx->pos < lx->len && is_digit(lx->src[lx->pos])) {
                acc = fold(acc, 10, (u64)(lx->src[lx->pos] - '0'), &of);
                adv(lx);
            }
        }
        tk->kind = (u8)TK_INT_LIT;
        tk->int_of = of;
        tk->pad = 0;
        tk->span.file = lx->file;
        tk->span.line = sline;
        tk->span.col = scol;
        tk->v.int_val = acc;
        return 0;
    }

    /* Symbols, longest match first (syntax.md §3.5, §3.6). */
    {
        u8 next = (lx->pos + 1 < lx->len) ? lx->src[lx->pos + 1] : (u8)0;
        u8 kind;
        int two = 0;
        switch (c) {
        case '(': kind = (u8)TK_LPAREN;    break;
        case ')': kind = (u8)TK_RPAREN;    break;
        case '{': kind = (u8)TK_LBRACE;    break;
        case '}': kind = (u8)TK_RBRACE;    break;
        case '[': kind = (u8)TK_LBRACKET;  break;
        case ']': kind = (u8)TK_RBRACKET;  break;
        case ',': kind = (u8)TK_COMMA;     break;
        case ';': kind = (u8)TK_SEMI;      break;
        case ':': kind = (u8)TK_COLON;     break;
        case '+': kind = (u8)TK_PLUS;      break;
        case '*': kind = (u8)TK_STAR;      break;
        case '/': kind = (u8)TK_SLASH;     break;
        case '%': kind = (u8)TK_PERCENT;   break;
        case '&': kind = (u8)TK_AMP;       break;
        case '|': kind = (u8)TK_PIPE;      break;
        case '^': kind = (u8)TK_CARET;     break;
        case '~': kind = (u8)TK_TILDE;     break;
        case '.': kind = (u8)TK_DOT;       break;
        case '-':
            if (next == '>') { kind = (u8)TK_ARROW;  two = 1; }
            else             kind = (u8)TK_MINUS;
            break;
        case '=':
            if (next == '=') { kind = (u8)TK_EQ;     two = 1; }
            else             kind = (u8)TK_ASSIGN;
            break;
        case '!':
            if (next == '=') { kind = (u8)TK_NE;     two = 1; }
            else             kind = (u8)TK_BANG;
            break;
        case '<':
            if (next == '<')      { kind = (u8)TK_SHL; two = 1; }
            else if (next == '=') { kind = (u8)TK_LE;  two = 1; }
            else                  kind = (u8)TK_LT;
            break;
        case '>':
            if (next == '>')      { kind = (u8)TK_SHR; two = 1; }
            else if (next == '=') { kind = (u8)TK_GE;  two = 1; }
            else                  kind = (u8)TK_GT;
            break;
        default:
            return fail_unexpected(lx, c, sline, scol);
        }
        adv(lx);
        if (two)
            adv(lx);
        emit(lx, tk, kind, sline, scol);
        return 0;
    }
}
