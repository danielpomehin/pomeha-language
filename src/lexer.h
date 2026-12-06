/* lexer.h — pomeha stage 1 interface: token structures and lexer state.
   Token layout is fixed by docs/ast.md §2–§3 (T6); token forms by
   docs/syntax.md v0.1 §3. Consumed by the parser (architecture.md §2). */

#ifndef POMEHA_LEXER_H
#define POMEHA_LEXER_H

#include <stdint.h>

/* Fixed-width typedefs. Their home is src/common.h (architecture.md §2);
   common.h does not exist yet, so they are defined here until it lands. */
typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

/* Shared value types (docs/ast.md §2). Span locates the START of a token:
   1-based line and column; col counts BYTES since the last LF (tabs and CR
   are ordinary bytes, no tab expansion). Slice references bytes in the
   source buffer, which stays alive for the whole run. */
typedef struct { u32 file; u32 line; u32 col; } Span;   /* 12 bytes */
typedef struct { u32 off; u32 len; } Slice;             /* 8 bytes */

/* TokenKind — the fixed order of docs/ast.md §3.1, stored as u8. The list
   enumerates 29 symbol kinds (syntax.md §3.5 has 29 symbols), so the kinds
   number 53: 12 keywords + 9 type names + TK_IDENT + TK_INT_LIT + 29 + TK_EOF
   (the prose "52" in ast.md §3.1/§9 miscounts its own list). */
typedef enum {
    /* keywords (syntax.md §3.3) */
    TK_AS, TK_BREAK, TK_CONTINUE, TK_ELSE, TK_FALSE, TK_FN,
    TK_IF, TK_LET, TK_MUT, TK_RETURN, TK_TRUE, TK_WHILE,
    /* primitive type names (syntax.md §3.3) */
    TK_T_BOOL, TK_T_I8, TK_T_I16, TK_T_I32, TK_T_I64,
    TK_T_U8, TK_T_U16, TK_T_U32, TK_T_U64,
    /* identifier and literal */
    TK_IDENT, TK_INT_LIT,
    /* symbols (syntax.md §3.5) */
    TK_LPAREN, TK_RPAREN, TK_LBRACE, TK_RBRACE, TK_LBRACKET, TK_RBRACKET,
    TK_COMMA, TK_SEMI, TK_COLON, TK_ARROW, TK_ASSIGN, TK_EQ, TK_NE,
    TK_LT, TK_LE, TK_GT, TK_GE, TK_PLUS, TK_MINUS, TK_STAR, TK_SLASH,
    TK_PERCENT, TK_SHL, TK_SHR, TK_AMP, TK_PIPE, TK_CARET, TK_TILDE, TK_BANG,
    /* terminator */
    TK_EOF
} TokenKind;

_Static_assert(TK_EOF == 52, "TokenKind must match the ast.md 3.1 fixed-order list");

/* Token (docs/ast.md §3.2, exact layout). */
typedef struct {
    u8   kind;     /* TokenKind */
    u8   int_of;   /* TK_INT_LIT: 1 = digits exceed u64, value below is mod 2^64; else 0 */
    u16  pad;      /* always written as 0, never read */
    Span span;
    union {
        u64   int_val;  /* TK_INT_LIT: literal magnitude, mod 2^64 when int_of = 1 */
        Slice name;     /* TK_IDENT: source slice */
    } v;
} Token;   /* sizeof = 24, align 8 */

_Static_assert(sizeof(Span) == 12, "Span must be 12 bytes (docs/ast.md 10.3)");
_Static_assert(sizeof(Slice) == 8, "Slice must be 8 bytes (docs/ast.md 10.3)");
_Static_assert(sizeof(Token) == 24, "Token must be 24 bytes (docs/ast.md 10.3)");
_Static_assert(_Alignof(Token) == 8, "Token must be 8-aligned (docs/ast.md 10.3)");

/* Lexer state: all state is explicit in this struct, no globals. */
typedef struct {
    const u8   *src;       /* file bytes */
    u32         len;       /* file length in bytes (a file is at most 2^32-1, ast.md §2) */
    u32         pos;       /* offset of the next unread byte */
    u32         file;      /* file index written into every Span */
    u32         line;      /* current line, 1-based */
    u32         col;       /* current column in bytes since the last LF, 1-based */
    u8          err;       /* 1 after the first lexical error; sticky, no recovery */
    u32         err_line;  /* position of the first error */
    u32         err_col;
    const char *err_msg;   /* static message, or err_buf for the character case */
    char        err_buf[32]; /* formatted "unexpected character 'c'" / "byte 0xNN" */
} Lexer;

/* Reset the state for one file: bytes [src, src+len), file index `file`
   written into every Span. No allocation. */
void lexer_init(Lexer *lx, u32 file, const u8 *src, u32 len);

/* Produce the next token into *tk; returns 0 on success, 1 on the first
   lexical error. Success: whitespace and comments are skipped (syntax.md
   §3.1); the end of the file yields TK_EOF whose span is one past the last
   byte, and further calls keep yielding the same EOF. Error: records the
   position (err_line/err_col) and message (err_msg) in the lexer state,
   leaves *tk untouched, and stops — every later call returns 1 without
   side effects, and no token is produced after an error. */
int lexer_next(Lexer *lx, Token *tk);

#endif /* POMEHA_LEXER_H */
