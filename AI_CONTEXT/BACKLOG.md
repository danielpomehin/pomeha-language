Record the doc lock in PROJECT.md and the T5 change list in LOG.md.
Sync README.md overview with the locked docs, if they changed.
Design AST node layout and memory model from the locked docs/syntax.md.
Implement the lexer per docs/syntax.md with C unit tests.
Implement the parser with an AST dump command for inspection.
Semantic checks, then codegen for the UEFI target; first runnable .efi in QEMU.
Add the Linux x86_64 target.
