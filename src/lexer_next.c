/* lexer: lexer_next. */

#include "lexer_priv.h"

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
            lexer_adv(lx);
            continue;
        }
        if (c == '/' && lx->pos + 1 < lx->len && lx->src[lx->pos + 1] == '/') {
            lexer_adv(lx);   /* "//": contents run to the next LF or the end of file */
            lexer_adv(lx);
            while (lx->pos < lx->len && lx->src[lx->pos] != '\n')
                lexer_adv(lx);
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
        lexer_adv(lx);
        while (lx->pos < lx->len && is_ident_char(lx->src[lx->pos]))
            lexer_adv(lx);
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
            lexer_adv(lx);   /* 0x */
            lexer_adv(lx);
            if (lx->pos >= lx->len || !is_hex_digit(lx->src[lx->pos]))
                return lexer_fail(lx, sline, scol,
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
                lexer_adv(lx);
            }
        } else if (c == '0' && lx->pos + 1 < lx->len && lx->src[lx->pos + 1] == 'b') {
            lexer_adv(lx);   /* 0b */
            lexer_adv(lx);
            if (lx->pos >= lx->len || (lx->src[lx->pos] != '0' && lx->src[lx->pos] != '1'))
                return lexer_fail(lx, sline, scol,
                            "invalid binary literal: no digit after 0b");
            while (lx->pos < lx->len &&
                   (lx->src[lx->pos] == '0' || lx->src[lx->pos] == '1')) {
                acc = fold(acc, 2, (u64)(lx->src[lx->pos] - '0'), &of);
                lexer_adv(lx);
            }
        } else {
            while (lx->pos < lx->len && is_digit(lx->src[lx->pos])) {
                acc = fold(acc, 10, (u64)(lx->src[lx->pos] - '0'), &of);
                lexer_adv(lx);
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
        lexer_adv(lx);
        if (two)
            lexer_adv(lx);
        emit(lx, tk, kind, sline, scol);
        return 0;
    }
}
