## T5 Review and lock the four design docs
Files: docs/syntax.md, docs/architecture.md, docs/backend.md, docs/testing.md
Do: Review the four docs as one set and fix every inconsistency in place so they agree with each other, with the project priorities (1 memory, 2 speed, 3 explicitness, 4 AI-friendliness, 5 minimal core) and with the hard rules (zero dependencies, no FFI, no inline or external assembly, no implicit behavior). Check: pipeline stages vs src/ module layout (architecture.md); backend strategy vs targets (backend.md); test approach vs targets (testing.md); grammar completeness and zero-implicit rules (syntax.md). Targets stated identically everywhere: first target UEFI x86_64 (PE32+), second Linux x86_64 (ELF64), QEMU+OVMF test-only. Do not add features. After fixes add one line `Status: locked v0.1 (2026-12-05)` at the top of each doc. Acceptance: no contradictions or TBD items remain across the four docs; each doc starts with the lock line; patches are output with a one-line-per-change list for PROJECT.md/LOG.md.

## Backlog
Record the doc lock in PROJECT.md and the T5 change list in LOG.md.
Sync README.md overview with the locked docs, if they changed.
Design AST node layout and memory model from the locked docs/syntax.md.
Implement the lexer per docs/syntax.md with C unit tests.
Implement the parser with an AST dump command for inspection.
Semantic checks, then codegen for the UEFI target; first runnable .efi in QEMU.
Add the Linux x86_64 target.
