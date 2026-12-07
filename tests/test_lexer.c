/* test_lexer.c — host unit tests for the stage 1 lexer (docs/testing.md
   layer 1). Own main(), explicit assertions, no test framework, C11
   standard headers only, zero dependencies. Covers every token kind,
   the boundary cases of docs/syntax.md §3 and the lexical error cases. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/lexer.h"

static int g_fail = 0;

static void check(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}

#define MAXT 512
static Token T[MAXT];
static int N;            /* tokens produced, EOF included */
static int LERR;         /* 1 when the lexer reported the first error */
static Lexer L;
static const char *SRC;  /* source of the current run, for slice checks */

/* Lex the whole string: 0 = clean run ending in EOF, 1 = lexical error. */
static int lex(const char *src)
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

static int kind_is(int i, int kind)
{
    return i < N && T[i].kind == kind;
}

static int int_is(int i, u64 val, int of)
{
    return kind_is(i, TK_INT_LIT) && T[i].int_of == (u8)of && T[i].v.int_val == val;
}

static int ident_is(int i, const char *s)
{
    return kind_is(i, TK_IDENT) && T[i].v.name.len == strlen(s) &&
           memcmp(SRC + T[i].v.name.off, s, strlen(s)) == 0;
}

static int span_is(int i, u32 line, u32 col)
{
    return i < N && T[i].span.file == 0 && T[i].span.line == line &&
           T[i].span.col == col;
}

static void ck(int ok, const char *name)
{
    check(ok, name);
}

static void err_at(const char *src, u32 line, u32 col, const char *name)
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

static void test_keywords(void)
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

static void test_struct_and_dot(void)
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

static void test_union(void)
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

static void test_type_names(void)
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

static void test_identifiers(void)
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

static void test_reserved_prefix_identifiers(void)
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

static void test_integer_literals(void)
{
    ck(lex("0 1 7 42 007") == 0, "int decimal: clean run");
    ck(int_is(0, 0, 0), "int decimal: 0");
    ck(int_is(1, 1, 0), "int decimal: 1");
    ck(int_is(2, 7, 0), "int decimal: 7");
    ck(int_is(3, 42, 0), "int decimal: 42");
    ck(int_is(4, 7, 0), "int decimal: leading zeros stay decimal (no octal)");

    ck(lex("0x0 0xff 0xFF 0x10 0x1a2B3c") == 0, "int hex: clean run");
    ck(int_is(0, 0x0, 0), "int hex: 0x0");
    ck(int_is(1, 0xff, 0), "int hex: 0xff lowercase");
    ck(int_is(2, 0xFF, 0), "int hex: 0xFF uppercase digits");
    ck(int_is(3, 0x10, 0), "int hex: 0x10");
    ck(int_is(4, 0x1a2B3c, 0), "int hex: mixed case digits");

    ck(lex("0b0 0b1 0b1011 0b11110000") == 0, "int binary: clean run");
    ck(int_is(0, 0, 0), "int binary: 0b0");
    ck(int_is(1, 1, 0), "int binary: 0b1");
    ck(int_is(2, 11, 0), "int binary: 0b1011");
    ck(int_is(3, 240, 0), "int binary: 0b11110000");

    ck(lex("18446744073709551615") == 0, "int max: clean run");
    ck(int_is(0, 18446744073709551615ULL, 0), "int max: u64 maximum, int_of 0");

    ck(lex("18446744073709551616") == 0, "int over: clean run");
    ck(int_is(0, 0, 1), "int over: 2^64 keeps int_of 1, value mod 2^64");

    ck(lex("18446744073709551617") == 0, "int over+1: clean run");
    ck(int_is(0, 1, 1), "int over+1: value mod 2^64");

    ck(lex("0x10000000000000000") == 0, "hex over: clean run");
    ck(int_is(0, 0, 1), "hex over: 2^64 flags and wraps");

    ck(lex("0xFFFFFFFFFFFFFFFFF") == 0, "hex over 17F: clean run");
    ck(int_is(0, 18446744073709551615ULL, 1),
       "hex over: 17 hex digits wrap to all ones");

    ck(lex("0b100000000000000000000000000000000000000000000000000000000000000000"
           "00000000") == 0, "bin over: clean run");
    ck(int_is(0, 0, 1), "bin over: 1 bit shifted past u64 wraps to 0");
}

static void test_lowercase_prefixes(void)
{
    /* prefixes are lowercase (syntax.md §3.4): 0X/0B are not prefixes */
    ck(lex("0X1 0B1") == 0, "prefix case: clean run");
    ck(N == 5 && kind_is(4, TK_EOF), "prefix case: token count");
    ck(int_is(0, 0, 0) && ident_is(1, "X1"), "prefix case: 0X1 -> 0, X1");
    ck(int_is(2, 0, 0) && ident_is(3, "B1"), "prefix case: 0B1 -> 0, B1");
}

static void test_munch_splits_after_literals(void)
{
    /* maximal munch inside a token form: digits are consumed greedily, the
       run stops at the first non-digit and the next token starts there */
    ck(lex("0b12") == 0 && N == 3, "munch: 0b12 -> 0b1, 2");
    ck(int_is(0, 1, 0) && int_is(1, 2, 0), "munch: 0b12 values");
    ck(lex("0x1g") == 0 && N == 3, "munch: 0x1g -> 0x1, g");
    ck(int_is(0, 1, 0) && ident_is(1, "g"), "munch: 0x1g tokens");
    ck(lex("123abc") == 0 && N == 3, "munch: 123abc -> 123, abc");
    ck(int_is(0, 123, 0) && ident_is(1, "abc"), "munch: 123abc tokens");
    ck(lex("1_0") == 0 && N == 3, "munch: 1_0 -> 1, _0 (no underscores)");
    ck(int_is(0, 1, 0) && ident_is(1, "_0"), "munch: 1_0 tokens");
}

/* ---- symbols ---- */

static void test_single_char_symbols(void)
{
    static const int ks[22] = { TK_LPAREN, TK_RPAREN, TK_LBRACE, TK_RBRACE,
        TK_LBRACKET, TK_RBRACKET, TK_COMMA, TK_SEMI, TK_COLON, TK_ASSIGN,
        TK_LT, TK_GT, TK_PLUS, TK_MINUS, TK_STAR, TK_SLASH, TK_PERCENT,
        TK_AMP, TK_PIPE, TK_CARET, TK_TILDE, TK_BANG };
    static const char *src =
        "( ) { } [ ] , ; : = < > + - * / % & | ^ ~ !";
    int i;
    ck(lex(src) == 0, "symbols 1-char: clean run");
    ck(N == 23 && kind_is(22, TK_EOF), "symbols 1-char: 22 tokens then EOF");
    for (i = 0; i < 22; i++) {
        char buf[64];
        sprintf(buf, "symbols 1-char: kind %d", i);
        ck(kind_is(i, ks[i]), buf);
        ck(T[i].v.name.len == 0 && T[i].v.name.off == 0, "symbols 1-char: no slice");
    }
}

static void test_two_char_symbols(void)
{
    static const int ks[7] = { TK_ARROW, TK_EQ, TK_NE, TK_LE, TK_GE, TK_SHL, TK_SHR };
    int i;
    ck(lex("-> == != <= >= << >>") == 0, "symbols 2-char: clean run");
    ck(N == 8 && kind_is(7, TK_EOF), "symbols 2-char: 7 tokens then EOF");
    for (i = 0; i < 7; i++) {
        char buf[64];
        sprintf(buf, "symbols 2-char: kind %d", i);
        ck(kind_is(i, ks[i]), buf);
    }
}

static void test_symbol_maximal_munch(void)
{
    /* maximal munch (syntax.md §3.6): the longest match wins */
    ck(lex("->-") == 0 && N == 3 && kind_is(0, TK_ARROW) && kind_is(1, TK_MINUS),
       "munch symbols: -> then -");
    ck(lex("=-") == 0 && N == 3 && kind_is(0, TK_ASSIGN) && kind_is(1, TK_MINUS),
       "munch symbols: = then -");
    ck(lex("===") == 0 && N == 3 && kind_is(0, TK_EQ) && kind_is(1, TK_ASSIGN),
       "munch symbols: == then =");
    ck(lex("!==") == 0 && N == 3 && kind_is(0, TK_NE) && kind_is(1, TK_ASSIGN),
       "munch symbols: != then =");
    ck(lex("<<<") == 0 && N == 3 && kind_is(0, TK_SHL) && kind_is(1, TK_LT),
       "munch symbols: << then <");
    ck(lex(">>>") == 0 && N == 3 && kind_is(0, TK_SHR) && kind_is(1, TK_GT),
       "munch symbols: >> then >");
    ck(lex("<<=") == 0 && N == 3 && kind_is(0, TK_SHL) && kind_is(1, TK_ASSIGN),
       "munch symbols: << then =");
    ck(lex("<==") == 0 && N == 3 && kind_is(0, TK_LE) && kind_is(1, TK_ASSIGN),
       "munch symbols: <= then =");
    ck(lex("!==-") == 0 && N == 4 && kind_is(0, TK_NE) &&
       kind_is(1, TK_ASSIGN) && kind_is(2, TK_MINUS),
       "munch symbols: != then = then -");
    /* the example of syntax.md §3.6: a>>b lexes a, >>, b */
    ck(lex("a>>b") == 0 && N == 4 && ident_is(0, "a") && kind_is(1, TK_SHR) &&
       ident_is(2, "b"), "munch symbols: a>>b per syntax.md 3.6");
    ck(lex("a->b") == 0 && N == 4 && ident_is(0, "a") && kind_is(1, TK_ARROW) &&
       ident_is(2, "b"), "munch symbols: a->b");
    ck(lex("x<=y>=z==w!=v") == 0 && N == 10 && kind_is(1, TK_LE) &&
       kind_is(3, TK_GE) && kind_is(5, TK_EQ) && kind_is(7, TK_NE),
       "munch symbols: comparison chain");
    ck(lex("if(x){return;}") == 0 && N == 9 && kind_is(0, TK_IF) &&
       kind_is(1, TK_LPAREN) && ident_is(2, "x") && kind_is(3, TK_RPAREN) &&
       kind_is(4, TK_LBRACE) && kind_is(5, TK_RETURN) && kind_is(6, TK_SEMI) &&
       kind_is(7, TK_RBRACE), "whitespace separation: if(x){return;}");
    ck(lex("1+2") == 0 && N == 4 && int_is(0, 1, 0) && kind_is(1, TK_PLUS) &&
       int_is(2, 2, 0), "whitespace separation: 1+2");
}

/* ---- whitespace, comments, spans ---- */

static void test_whitespace_and_comments(void)
{
    ck(lex("") == 0 && N == 1 && kind_is(0, TK_EOF), "empty source: EOF only");
    ck(span_is(0, 1, 1), "empty source: EOF span (1,1)");

    ck(lex(" \t\r\n \t\r") == 0 && N == 1 && kind_is(0, TK_EOF),
       "whitespace: all four forms, no tokens");
    ck(span_is(0, 2, 4), "whitespace: EOF after run ends mid-line");

    ck(lex("\n\nx") == 0 && N == 2 && ident_is(0, "x"), "lines: x on line 3");
    ck(span_is(0, 3, 1), "lines: span of x is (3,1)");
    ck(span_is(1, 3, 2), "lines: EOF span after x");

    ck(lex("// hello world") == 0 && N == 1 && kind_is(0, TK_EOF),
       "comment: contents ignored, runs to EOF");
    ck(span_is(0, 1, 15), "comment: EOF one past the last byte");

    ck(lex("//") == 0 && N == 1 && kind_is(0, TK_EOF), "comment: bare //");
    ck(lex("x//y") == 0 && N == 2 && ident_is(0, "x") && kind_is(1, TK_EOF),
       "comment: starts mid-line after a token");

    ck(lex("// a\nb") == 0 && N == 2 && ident_is(0, "b"),
       "comment: ends at LF, next token follows");
    ck(span_is(0, 2, 1), "comment: next token on line 2");

    ck(lex("// \t symbols @@@ /* */ //\nx") == 0 && N == 2 && ident_is(0, "x"),
       "comment: any contents, no block comments");

    ck(lex("1//2\n3") == 0 && N == 3 && int_is(0, 1, 0) && int_is(1, 3, 0),
       "comment: 1//2 is literal then comment");
    ck(span_is(1, 2, 1), "comment: 3 is on line 2");

    ck(lex("1/2") == 0 && N == 4 && int_is(0, 1, 0) && kind_is(1, TK_SLASH) &&
       int_is(2, 2, 0), "division: single slash is TK_SLASH");
}

static void test_spans(void)
{
    /* col counts BYTES since the last LF: tabs and CR are ordinary bytes
       (docs/ast.md §2) */
    ck(lex("\t\tx") == 0 && span_is(0, 1, 3), "span: tab counts as one byte");
    ck(lex("a\rb") == 0 && N == 3 && span_is(0, 1, 1) && span_is(1, 1, 3),
       "span: CR is an ordinary byte, not a line break");
    ck(lex("a\r\nb") == 0 && N == 3 && span_is(0, 1, 1) && span_is(1, 2, 1),
       "span: CRLF breaks the line at the LF");
    ck(lex("x") == 0 && span_is(1, 1, 2), "eof span: one past last byte");
    ck(lex("x\n") == 0 && span_is(1, 2, 1), "eof span: after final LF");
    ck(lex("x\r\n") == 0 && span_is(1, 2, 1), "eof span: after final CRLF");
    ck(lex("\n") == 0 && span_is(0, 2, 1), "eof span: lone LF");
    ck(lex("let x = 12;\nlet y = 0xFF;\n") == 0 && N == 11,
       "spans: multi-line clean run");
    ck(span_is(0, 1, 1) && span_is(1, 1, 5) && span_is(3, 1, 9) &&
       span_is(4, 1, 11) && span_is(5, 2, 1) && span_is(8, 2, 9) &&
       span_is(9, 2, 13) && span_is(10, 3, 1),
       "spans: line and col per token");
}

/* ---- lexical errors: report position and message, then stop ---- */

static void test_errors(void)
{
    /* a character that cannot start any token (syntax.md §3.6) */
    err_at("@", 1, 1, "error char @");
    err_at("  @", 1, 3, "error char after spaces");
    err_at("$ . ? \" ' \\", 1, 1, "error char $ first");
    err_at("#", 1, 1, "error char #");
    err_at("\n\n#", 3, 1, "error char position line 3");
    err_at("\x01", 1, 1, "error byte control 0x01");
    err_at("\x0B", 1, 1, "error byte vertical tab is not whitespace");
    err_at("\x7F", 1, 1, "error byte DEL");
    err_at("\xC3\xA9", 1, 1, "error byte non-ASCII (UTF-8 lead)");
    err_at("x \xC3\xA9", 1, 3, "error byte non-ASCII after token");

    /* hex/binary prefixes commit the token: at least one digit is required
       after 0x and 0b (syntax.md §3.4) */
    err_at("0x", 1, 1, "error hex bare prefix at EOF");
    err_at("0xg", 1, 1, "error hex prefix no digit");
    err_at("0x + 1", 1, 1, "error hex prefix space");
    err_at("0b", 1, 1, "error bin bare prefix at EOF");
    err_at("0b2", 1, 1, "error bin prefix no binary digit");
    err_at("\nlet x = 0x;\n", 2, 9, "error hex prefix position");

    /* tokens before the error were produced; the error is then final */
    ck(lex("1+@") == 1 && N == 2 && int_is(0, 1, 0) && kind_is(1, TK_PLUS),
       "error stop: tokens before the error remain");
    check(L.err_line == 1 && L.err_col == 3, "error stop: position of @");

    /* sticky: no token after the error, no recovery */
    {
        Token t;
        memset(&t, 0xAB, sizeof t);
        check(lexer_next(&L, &t) == 1, "sticky: next call returns 1");
        check(t.kind == (u8)0xAB && t.int_of == (u8)0xAB && t.pad == (u16)0xABAB,
              "sticky: token untouched");
        check(L.err_line == 1 && L.err_col == 3, "sticky: error fields stable");
        check(L.err_msg[0] != 0, "sticky: message set");
    }

    /* error messages distinguish the cases */
    ck(lex("@") == 1 && strcmp(L.err_msg, "unexpected character '@'") == 0,
       "message: printable character");
    ck(lex("\x01") == 1 && strcmp(L.err_msg, "unexpected byte 0x01") == 0,
       "message: control byte in hex");
    ck(lex("\xC3\xA9") == 1 && strcmp(L.err_msg, "unexpected byte 0xC3") == 0,
       "message: non-ASCII byte in hex");
    ck(lex("0x") == 1 &&
       strcmp(L.err_msg, "invalid hexadecimal literal: no digit after 0x") == 0,
       "message: hex prefix");
    ck(lex("0b") == 1 &&
       strcmp(L.err_msg, "invalid binary literal: no digit after 0b") == 0,
       "message: binary prefix");

    /* pad is always 0 and int_of 0 outside TK_INT_LIT */
    ck(lex("let fn ( ) 1 x") == 0, "fields: clean run");
    {
        int i, ok = 1;
        for (i = 0; i < N; i++)
            if (T[i].pad != 0 || (T[i].kind != TK_INT_LIT && T[i].int_of != 0))
                ok = 0;
        ck(ok, "fields: pad 0 everywhere, int_of only on TK_INT_LIT");
    }
}

/* ---- smoke test: every one of the 56 kinds appears in one stream ---- */

static const char *SMOKE =
    "// every construct lexes\n"
    "let FB: *u8 = 0xB8000 as *u8;\n"
    "let mut POKED: u64 = 0;\n"
    "let MASK: [4]u8 = [1, 2, 4, 8];\n"
    "struct Point { x: u32, y: u32 }\n"
    "union Cell { whole: u64, byte: u8, halves: [2]u32 }\n"
    "let mut ORIGIN: Point = { x: 0, y: 0 };\n"
    "let mut CELL: Cell = { whole: 0 };\n"
    "fn poke(addr: u64, byte: u8) {\n"
    "    let p: *u8 = addr as *u8;\n"
    "    *p = byte;\n"
    "    return;\n"
    "}\n"
    "fn main() -> i32 {\n"
    "    let mut i: u32 = 0;\n"
    "    while i < 10 {\n"
    "        if i == 2 { i = i + 1; continue; } else { break; }\n"
    "        if i > 0 & i <= 3 | false { i = i + 1; }\n"
    "        if true { POKED = POKED + (i % 3) - (i / 2) * (1 << 2);\n"
    "                  POKED = POKED >> 1 ^ ~i;\n"
    "                  i = i >= 2;\n"
    "        }\n"
    "    }\n"
    "    ORIGIN.y = ORIGIN.x;\n"
    "    CELL.byte = CELL.halves[0];\n"
    "    let neg: i64 = -1;\n"
    "    let s16: i16 = -2;\n"
    "    let u16v: u16 = 0xFFFF;\n"
    "    let t: i8 = ~0 as i8 ^ 0b1010;\n"
    "    let ok: bool = (POKED != 0) & !(false) | (true);\n"
    "    return 0;\n"
    "}\n";

static void test_smoke_all_kinds(void)
{
    int seen[TK_EOF + 1];
    int i, ok = 1;
    memset(seen, 0, sizeof seen);
    ck(lex(SMOKE) == 0, "smoke: clean run");
    ck(kind_is(N - 1, TK_EOF), "smoke: ends in EOF");
    ck(span_is(N - 1, 33, 1), "smoke: EOF span on the final line");
    for (i = 0; i < N; i++) {
        if (T[i].pad != 0)
            ok = 0;
        seen[T[i].kind] = 1;
    }
    ck(ok, "smoke: pad 0 on every token");
    for (i = 0; i <= (int)TK_EOF; i++) {
        char buf[64];
        sprintf(buf, "smoke: token kind %d seen", i);
        ck(seen[i] == 1, buf);
    }
}

int main(void)
{
    test_keywords();
    test_struct_and_dot();
    test_union();
    test_type_names();
    test_identifiers();
    test_reserved_prefix_identifiers();
    test_integer_literals();
    test_lowercase_prefixes();
    test_munch_splits_after_literals();
    test_single_char_symbols();
    test_two_char_symbols();
    test_symbol_maximal_munch();
    test_whitespace_and_comments();
    test_spans();
    test_errors();
    test_smoke_all_kinds();
    return g_fail ? 1 : 0;
}
