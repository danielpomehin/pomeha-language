## T1 Language syntax v0.1
Files: docs/syntax.md (new)
Do: Write docs/syntax.md and decide the pomeha v0.1 syntax (one choice, no alternatives). Optimize for AI-assisted development: small regular keyword set, one obvious way per construct, fully explicit (no implicit conversions, no implicit initialization, no overloading). Cover: program structure and entry point, function definitions, variables, integer types and widths, pointers, fixed-size arrays, if/while, operators, explicit casts, comments, identifier rules. Include the full EBNF grammar, one annotated example program using every construct, and an explicit out-of-scope list for v0.1. Acceptance: the grammar is complete enough to implement the lexer and parser from it; every included construct is justified against priorities 1-3; zero implicit behavior.

## T2 Compiler pipeline and module layout
Files: docs/architecture.md (new)
Do: Write docs/architecture.md: decide the compiler pipeline (lexer, parser, semantic check, codegen), the src/ module layout with one C file per stage plus shared headers, the error reporting style (all diagnostics explicit, fail fast, no silent recovery), and the internal target abstraction that lets the same codegen serve UEFI and Linux x86_64. Note the future self-hosting path without designing for it yet. Do not design AST data structures here; that is deferred until syntax v0.1 is locked. Acceptance: an explicit src/ file list with one-line responsibilities; no third-party dependencies; no decisions that depend on syntax details.

## T3 Backend strategy
Files: docs/backend.md (new)
Do: Write docs/backend.md: decide how the compiler produces x86_64 machine code with zero dependencies — direct machine-code emission or an internal assembler module — and specify both targets: UEFI (PE-COFF .efi image, Microsoft x64 calling convention) and Linux x86_64 (ELF executable, System V ABI). Document the instruction encoding strategy, register usage policy for minimal memory and speed, and how the two ABIs are abstracted. Acceptance: one chosen strategy with rationale against priorities 1-2; both binary formats and calling conventions specified precisely enough to implement; no external tools assumed.

## T4 Build script and test approach
Files: build.sh (new), src/main.c (new), docs/testing.md (new)
Do: Create build.sh that compiles all src/*.c with a plain C toolchain (cc) into build/pomeha; no make, no third-party build tools. Create src/main.c as the compiler entry placeholder (empty main, returns 0). Write docs/testing.md deciding the test approach: C unit tests per module run on the host, integration tests that compile a sample .pomeha program to the UEFI target and boot it in QEMU+OVMF, native execution for the Linux target; QEMU/OVMF are test-only infrastructure and never part of compiler, runtime or language output. Acceptance: ./build.sh produces a working executable; docs/testing.md states the test directory layout and how to add and run tests; all shipped artifacts keep the zero-dependency rule.

## Backlog
Record settled decisions in PROJECT.md: QEMU+OVMF as test infrastructure, Linux x86_64 as a second compiler target, syntax chosen by AI per project goals.
Review and lock the four design docs; record changes.
Design AST node layout and memory model from the locked syntax.
Implement the lexer per docs/syntax.md with C unit tests.
Implement the parser with an AST dump command for inspection.
Semantic checks, then codegen for the UEFI target; first runnable .efi in QEMU.
Add the Linux x86_64 target.