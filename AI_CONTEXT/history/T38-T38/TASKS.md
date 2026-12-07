## T38 size_of parser and AST v0.4
Files: src/parser.c, src/parser.h, docs/ast.md
Read: docs/syntax.md
Do: Add the size_of expression per syntax.md v0.4 §8.8: parse its exact operand form, add the node kind to parser.h following existing EX_* conventions. Document the node in docs/ast.md (bump to v0.4) with the contract: sema resolves and validates the operand type, codegen folds the byte size from AST layout via its existing cg layout helpers, the node stores no resolved size. Exact parser error messages and spans per §8.8. If §8.8 reserves size_of as a keyword (lexer change needed), stop and report instead of touching the lexer. Existing tests keep passing.
Check: -

