Record settled decisions in PROJECT.md: QEMU+OVMF as test infrastructure, Linux x86_64 as a second compiler target, syntax chosen by AI per project goals.
Review and lock the four design docs; record changes.
Design AST node layout and memory model from the locked syntax.
Implement the lexer per docs/syntax.md with C unit tests.
Implement the parser with an AST dump command for inspection.
Semantic checks, then codegen for the UEFI target; first runnable .efi in QEMU.
Add the Linux x86_64 target.
