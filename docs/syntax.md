Status: v0.5 (2026-12-06; v0.2 by task T21, union by task T23, size_of by task T27; each under the §13 process)

This document is split by section. References like `syntax.md §N` point into these parts:

- [01.md](syntax/01.md): 1. Design rules; 2. Program structure and entry point; 3. Lexical syntax; 3.1 Whitespace and comments; 3.2 Identifiers; 3.3 Reserved words; 3.4 Integer literals; 3.5 Symbols; 3.6 Token rules
- [02.md](syntax/02.md): 4. Types; 4.1 Integer types; 4.2 bool; 4.3 Pointer `*T`; 4.4 Fixed-size array `[N]T`; 4.5 Nothing else; 4.6 struct — named composite record (v0.2); 4.7 union — untagged variant storage (v0.3); 5. Variables and bindings
- [03.md](syntax/03.md): 6. Functions; 6.1 Definition; 6.2 Return; 6.3 Constant initializer (globals); 6.4 Calls; 6.5 Call statement; 6.6 Recursion; 7. Statements; 7.1 if; 7.2 Assignment; 7.3 while; 7.4 return
- [04.md](syntax/04.md): 8. Expressions and operators; 8.1 Precedence (highest first); 8.2 Typing of every operator; 8.3 Evaluation order; 8.4 No short-circuit; 8.5 Defined behavior (no undefined behavior); 8.6 Integer literal typing; 8.7 Casts: `expr as T`; 8.8 `size_of(T)` — compile-time byte size of a type (v0.4); 9. Poi
- 8.3 assignment: the target address is evaluated first, then the right-hand side, then the store (docs/syntax/04.md)
- [05.md](syntax/05.md): 11. Zero implicit behavior — binding checklist; 12. EBNF grammar; 12.1 Lexical grammar; 12.2 Syntactic grammar; 12.3 Parser notes; 13. Out of scope for v0.1
- [06.md](syntax/06.md): 14. Rationale (priorities 1–3); 15. Annotated example program
