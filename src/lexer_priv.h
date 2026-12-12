/* lexer.c — pomeha stage 1: bytes -> token stream (architecture.md §1–§2).
   Recognizes every token form of docs/syntax.md v0.3 §3: whitespace,
   comments, identifiers, the 23 reserved words, integer literals
   (decimal/hex/binary) and the 30 symbols. Maximal munch (§3.6); reserved
   words are matched exactly before identifier classification. The first
   lexical error is recorded in the lexer state and stops the run: no token
   after it, no recovery. */

#ifndef POMEHA_LEXER_PRIV_H
#define POMEHA_LEXER_PRIV_H

#include "lexer.h"

int reserved_lookup(const u8 *s, u32 len);

int is_ident_start(u8 c);

int is_ident_char(u8 c);

int is_digit(u8 c);

int is_hex_digit(u8 c);

void lexer_adv(Lexer *lx);

int lexer_fail(Lexer *lx, u32 line, u32 col, const char *msg);

char *lexer_put_str(char *p, const char *s);

int fail_unexpected(Lexer *lx, u8 c, u32 line, u32 col);

u64 fold(u64 acc, u64 base, u64 d, u8 *of);

void emit(Lexer *lx, Token *tk, u8 kind, u32 line, u32 col);

void lexer_init(Lexer *lx, u32 file, const u8 *src, u32 len);

int lexer_next(Lexer *lx, Token *tk);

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

#endif
