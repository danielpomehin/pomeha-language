/* test_lexer: check, lex, kind_is, int_is, ident_is, span_is, ck, err_at, test_keywords, test_struct_and_dot, test_union, test_type_names, test_identifiers, test.... */

#include "suite.h"

int g_fail = 0;

void check(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}

Token T[MAXT];

int N;  /* tokens produced, EOF included */

int LERR;  /* 1 when the lexer reported the first error */

Lexer L;

const char *SRC;  /* source of the current run, for slice checks */

/* Lex the whole string: 0 = clean run ending in EOF, 1 = lexical error. */
int lex(const char *src)
{
    SRC = src;
    lexer_init(&L, 0, (const u8 *)src, (u32)strlen(src));
    N = 0;
    LERR = 0;
    for (;;) {
        Token t;
        memset(&t, 0xAB, sizeof t);   /* sentinel: an error must not touch it */
        if (lexer_next(&L, &t)) {
            LERR = 1;
            break;
        }
        if (N >= MAXT)
            return -1;
        T[N++] = t;
        if (t.kind == TK_EOF)
            break;
    }
    return LERR ? 1 : 0;
}

int kind_is(int i, int kind)
{
    return i < N && T[i].kind == kind;
}

int int_is(int i, u64 val, int of)
{
    return kind_is(i, TK_INT_LIT) && T[i].int_of == (u8)of && T[i].v.int_val == val;
}

int ident_is(int i, const char *s)
{
    return kind_is(i, TK_IDENT) && T[i].v.name.len == strlen(s) &&
           memcmp(SRC + T[i].v.name.off, s, strlen(s)) == 0;
}

int span_is(int i, u32 line, u32 col)
{
    return i < N && T[i].span.file == 0 && T[i].span.line == line &&
           T[i].span.col == col;
}

void ck(int ok, const char *name)
{
    check(ok, name);
}

void err_at(const char *src, u32 line, u32 col, const char *name)
{
    char buf[128];
    sprintf(buf, "%s (error reported)", name);
    if (lex(src) != 1) {
        check(0, buf);
        return;
    }
    sprintf(buf, "%s (position)", name);
    check(L.err == 1 && L.err_line == line && L.err_col == col, buf);
    sprintf(buf, "%s (message)", name);
    check(L.err_msg != NULL && L.err_msg[0] != 0, buf);
}

/* ---- token kinds ---- */
void test_keywords(void)
{
    static const int ks[14] = { TK_AS, TK_BREAK, TK_CONTINUE, TK_ELSE,
        TK_FALSE, TK_FN, TK_IF, TK_LET, TK_MUT, TK_RETURN, TK_STRUCT,
        TK_TRUE, TK_UNION, TK_WHILE };
    int i, ok = 1;
    ok = lex("as break continue else false fn if let mut return struct true union while") == 0;
    ck(ok, "keywords: clean run");
    ck(N == 15 && kind_is(14, TK_EOF), "keywords: 14 tokens then EOF");
    for (i = 0; i < 14; i++) {
        char buf[64];
        sprintf(buf, "keywords: kind %d", i);
        ck(kind_is(i, ks[i]), buf);
    }
    ck(span_is(0, 1, 1) && span_is(1, 1, 4) && span_is(2, 1, 10) &&
       span_is(3, 1, 19) && span_is(4, 1, 24) && span_is(5, 1, 30) &&
       span_is(6, 1, 33) && span_is(7, 1, 36) && span_is(8, 1, 40) &&
       span_is(9, 1, 44) && span_is(10, 1, 51) && span_is(11, 1, 58) &&
       span_is(12, 1, 63) && span_is(13, 1, 69) && span_is(14, 1, 74),
       "keywords: spans 1-based, byte columns");
}

/* ---- struct keyword and dot (docs/syntax.md v0.2 §3.3, §3.5, §4.6) ---- */
void test_struct_and_dot(void)
{
    ck(lex("struct") == 0 && N == 2 && kind_is(0, TK_STRUCT),
       "struct: reserved word");
    ck(lex("structx structs Struct") == 0 && N == 4 &&
       ident_is(0, "structx") && ident_is(1, "structs") && ident_is(2, "Struct"),
       "struct: exact match, longer words stay identifiers");
    ck(lex(".") == 0 && N == 2 && kind_is(0, TK_DOT), "dot: symbol");
    ck(lex("a.b") == 0 && N == 4 && ident_is(0, "a") && kind_is(1, TK_DOT) &&
       ident_is(2, "b"), "dot: field selector between identifiers");
    ck(lex("s.rows[0].v") == 0 && N == 9 && ident_is(0, "s") &&
       kind_is(1, TK_DOT) && ident_is(2, "rows") && kind_is(3, TK_LBRACKET) &&
       int_is(4, 0, 0) && kind_is(5, TK_RBRACKET) && kind_is(6, TK_DOT) &&
       ident_is(7, "v"), "dot: chained field and index munch");
    ck(lex("struct Point { x: u32, y: u32 }") == 0 && N == 12 &&
       kind_is(0, TK_STRUCT) && ident_is(1, "Point") && kind_is(2, TK_LBRACE) &&
       ident_is(3, "x") && kind_is(4, TK_COLON) && kind_is(5, TK_T_U32) &&
       kind_is(6, TK_COMMA) && ident_is(7, "y") && kind_is(8, TK_COLON) &&
       kind_is(9, TK_T_U32) && kind_is(10, TK_RBRACE),
       "struct: declaration lexes as keyword + identifiers");
    /* '.' is a single-character symbol: no two-character form starts with it */
    ck(lex("..") == 0 && N == 3 && kind_is(0, TK_DOT) && kind_is(1, TK_DOT),
       "dot: maximal munch stops at one character");
}

/* ---- union keyword (docs/syntax.md v0.3 §3.3, §4.7) ---- */
void test_union(void)
{
    ck(lex("union") == 0 && N == 2 && kind_is(0, TK_UNION),
       "union: reserved word");
    ck(lex("unionx unions Union") == 0 && N == 4 &&
       ident_is(0, "unionx") && ident_is(1, "unions") && ident_is(2, "Union"),
       "union: exact match, longer words stay identifiers");
    ck(lex("union Cell { whole: u64, byte: u8, halves: [2]u32 }") == 0 &&
       N == 19 && kind_is(0, TK_UNION) && ident_is(1, "Cell") &&
       kind_is(2, TK_LBRACE) && ident_is(3, "whole") &&
       kind_is(4, TK_COLON) && kind_is(5, TK_T_U64) && kind_is(6, TK_COMMA) &&
       ident_is(7, "byte") && kind_is(8, TK_COLON) && kind_is(9, TK_T_U8) &&
       kind_is(10, TK_COMMA) && ident_is(11, "halves") &&
       kind_is(12, TK_COLON) && kind_is(13, TK_LBRACKET) && int_is(14, 2, 0) &&
       kind_is(15, TK_RBRACKET) && kind_is(16, TK_T_U32) &&
       kind_is(17, TK_RBRACE),
       "union: declaration lexes as keyword + identifiers");
}

void test_type_names(void)
{
    static const int ks[9] = { TK_T_BOOL, TK_T_I8, TK_T_I16, TK_T_I32,
        TK_T_I64, TK_T_U8, TK_T_U16, TK_T_U32, TK_T_U64 };
    static const char *names[9] = { "bool", "i8", "i16", "i32", "i64",
        "u8", "u16", "u32", "u64" };
    int i;
    ck(lex("bool i8 i16 i32 i64 u8 u16 u32 u64") == 0, "types: clean run");
    ck(N == 10 && kind_is(9, TK_EOF), "types: 9 tokens then EOF");
    for (i = 0; i < 9; i++) {
        char buf[64];
        sprintf(buf, "types: kind %s", names[i]);
        ck(kind_is(i, ks[i]), buf);
    }
}

void test_identifiers(void)
{
    ck(lex("foo _bar1 Baz qux_9 _ a") == 0, "identifiers: clean run");
    ck(N == 7 && kind_is(6, TK_EOF), "identifiers: 6 tokens then EOF");
    ck(ident_is(0, "foo"), "identifiers: foo");
    ck(ident_is(1, "_bar1"), "identifiers: _bar1");
    ck(ident_is(2, "Baz"), "identifiers: Baz (case-sensitive)");
    ck(ident_is(3, "qux_9"), "identifiers: qux_9");
    ck(ident_is(4, "_"), "identifiers: lone underscore");
    ck(ident_is(5, "a"), "identifiers: single letter");
    ck(T[1].v.name.off == 4, "identifiers: slice offset");
}

void test_reserved_prefix_identifiers(void)
{
    /* keyword and type-name recognition is exact match: longer words stay
       identifiers (syntax.md §3.6) */
    ck(lex("asx truex fn1 iff letx mut2 returnx whiled assert i8x u64_ If FN")
       == 0, "reserved prefixes: clean run");
    ck(N == 14 && kind_is(13, TK_EOF), "reserved prefixes: token count");
    ck(ident_is(0, "asx") && ident_is(1, "truex") && ident_is(2, "fn1") &&
       ident_is(3, "iff") && ident_is(4, "letx") && ident_is(5, "mut2") &&
       ident_is(6, "returnx") && ident_is(7, "whiled") && ident_is(8, "assert") &&
       ident_is(9, "i8x") && ident_is(10, "u64_") && ident_is(11, "If") &&
       ident_is(12, "FN"),
       "reserved prefixes: all identifiers");
}
