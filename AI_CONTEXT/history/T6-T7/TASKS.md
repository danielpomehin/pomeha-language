## T6 AST node layout and memory model
Files: docs/ast.md (new)
Read: docs/syntax.md, docs/architecture.md
Do: Design the AST from the locked docs/syntax.md v0.1. Cover every syntactic construct with an explicit node kind; define fixed C11 struct layouts (discriminant tag + fields, explicit variants, no hidden behavior); define the shared token struct (kind, span, value) that the lexer will fill and the parser will consume; define the memory model: arena/pool allocation per compilation phase, bulk free, no per-node malloc, aligned with priorities 1-2 (minimal memory, speed); state ownership and freeing explicitly. Acceptance: every construct in docs/syntax.md maps to a node kind with no gaps; layouts need nothing beyond C11 and zero dependencies; consistent with the pipeline stages in docs/architecture.md; no TBDs or placeholders.

## T7 Sync README.md with the locked v0.1 docs
Files: README.md
Read: docs/syntax.md, docs/architecture.md, docs/backend.md, docs/testing.md
Do: Reconcile README.md with the four locked docs (docs/syntax.md, docs/architecture.md, docs/backend.md, docs/testing.md): fix any drift on == and != defined on bool (4.2 byte semantics), PE32+ writer naming, entry `fn main() -> i32` on both targets, no .bss, UEFI-first / Linux-second target order, and the stated repo layout. Reference only files that exist; do not mention the upcoming docs/ast.md. Acceptance: no statement in README.md contradicts any locked doc; length stays close to the current 118 lines; English, token-efficient; no new sections beyond what the sync requires.

## Backlog
- Context upkeep: append T6/T7 outcomes to LOG.md, remove done items from BACKLOG.md.
- Implement the lexer per docs/syntax.md and the T6 token/type layout, with C unit tests.
- Implement the parser producing the T6 AST, with an AST dump command for inspection.
- Semantic checks per the locked docs.
- Codegen for the UEFI target; first runnable .efi in QEMU (pmemsave check per docs/testing.md).
- Add the Linux x86_64 target (ELF64 SysV writer).
