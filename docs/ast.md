Status: draft v0.4 (2026-12-07; draft v0.2 by task T21, union by task T26, size_of by task T38)

This document is split by section. References like `ast.md §N` point into these parts:

- [01.md](ast/01.md): 1. Principles; 2. Shared value types; 3. Token structure (lexer.h); 3.1 TokenKind; 3.2 Token; 3.3 Token stream layout; 4. Type nodes (src/ast.h)
- [02.md](ast/02.md): 5. Expression nodes; 6. Statement nodes
- [03.md](ast/03.md): 7. Declaration nodes and program root; 7.1 Union declarations (v0.3, syntax.md §4.7); 8. Constant initializer subset
- [04.md](ast/04.md): 9. Coverage: docs/syntax.md to token and node kinds; 10. Memory model; 10.1 Arenas; 10.2 Ownership and freeing; 10.3 Fixed sizes (x86_64 LP64; pinned with _Static_assert in src/ast.h); 11. Stage contracts over this layout; 12. Explicit limits
