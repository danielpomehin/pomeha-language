/* lexer: reserved_lookup, is_ident_start, is_ident_char, is_digit, is_hex_digit, lexer_adv, lexer_fail, lexer_put_str, fail_unexpected, fold, emit, lexer_init. */

#include "lexer_priv.h"

/* v0.5 reserves the keyword "builtin" (syntax.md §3.3, 15 keywords). The kind
   list in lexer.h is frozen — TK_EOF == 55 is pinned by a static assert and
   all 56 slots are taken — so the dedicated kind for this word is the one
   free u8 slot past that list, defined here (this task cannot edit a
   header). */
enum { TK_BUILTIN = 56 };

/* Kind of the reserved word matching s[0..len), or -1. */
int reserved_lookup(const u8 *s, u32 len)
{
    u32 i;

    /* "builtin" (v0.5): exact case-sensitive whole-word match, the same rule
       as the table below; no libc call. */
    if (len == 7) {
        u32 j;
        for (j = 0; j < 7 && (u8)"builtin"[j] == s[j]; j++) {}
        if (j == 7)
            return TK_BUILTIN;
    }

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

int is_ident_start(u8 c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

int is_ident_char(u8 c)
{
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

int is_digit(u8 c)
{
    return c >= '0' && c <= '9';
}

int is_hex_digit(u8 c)
{
    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/* Consume one byte, tracking line/column: LF advances the line, every other
   byte (tab and CR included) advances the byte column (ast.md §2). */
void lexer_adv(Lexer *lx)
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

int lexer_fail(Lexer *lx, u32 line, u32 col, const char *msg)
{
    lx->err = 1;
    lx->err_line = line;
    lx->err_col = col;
    lx->err_msg = msg;
    return 1;
}

char *lexer_put_str(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

/* Message for a byte that cannot start any token (syntax.md §3.6); formatted
   into err_buf so no C library is called (architecture.md §2). */
int fail_unexpected(Lexer *lx, u8 c, u32 line, u32 col)
{
    static const char HEX[] = "0123456789ABCDEF";
    char *p = lx->err_buf;
    p = lexer_put_str(p, "unexpected ");
    if (c >= 0x20 && c <= 0x7E) {
        p = lexer_put_str(p, "character '");
        *p++ = (char)c;
        *p++ = '\'';
    } else {
        p = lexer_put_str(p, "byte 0x");
        *p++ = HEX[c >> 4];
        *p++ = HEX[c & 0x0F];
    }
    *p = 0;
    return lexer_fail(lx, line, col, lx->err_buf);
}

/* acc = acc*base + d with the overflow flag of ast.md §3.2: the flag goes to
   1 when the true magnitude first exceeds u64, and the value continues
   modulo 2^64 from there. The check acc > (UINT64_MAX - d)/base is exact. */
u64 fold(u64 acc, u64 base, u64 d, u8 *of)
{
    if (!*of && acc > (UINT64_MAX - d) / base)
        *of = 1;
    return acc * base + d;
}

void emit(Lexer *lx, Token *tk, u8 kind, u32 line, u32 col)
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
