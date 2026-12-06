## T13 Wire UEFI target into main.c, first .efi verified
Files: src/main.c, tools/uefi_check.sh (new), tests/uefi_main.pomeha (new)
Read: src/codegen.h, docs/architecture.md, docs/backend.md, docs/testing.md, docs/syntax.md
Do: After a clean sema run in src/main.c, run the codegen stage on the UEFI target descriptor (codegen_init/codegen_run) and write the image with pe_write, per the pipeline and entry-stub contract (fn main() -> i32) in docs/architecture.md and docs/backend.md section 6; sema errors keep the existing single-message exit-1 path and AST dump mode stays unchanged. If docs/testing.md already defines the check program and expected result values, reuse them; otherwise tests/uefi_main.pomeha holds a minimal valid v0.1 program per docs/syntax.md. tools/uefi_check.sh encodes exactly the verification documented in docs/testing.md: build the image, boot it in QEMU+OVMF, pmemsave the result address, compare bytes, exit nonzero on any mismatch. Acceptance: build.sh builds clean and test mode passes all existing unit tests unchanged; a valid program produces a .efi that passes tools/uefi_check.sh; invalid programs still stop at the sema message before codegen runs.

## T14 ELF64 SysV writer with host unit tests
Files: src/elf.c (new), src/codegen.h, tests/test_elf.c (new)
Read: docs/backend.md, src/codegen.h, src/pe.c, tests/test_codegen.c
Do: Implement the ELF64 SysV writer for the Linux target exactly per docs/backend.md section 7 in src/elf.c: same section/fixup/label model as pe.c, one fixup patch pass, no .bss, entry contract fn main() -> i32; declare elf_write in src/codegen.h next to pe_write in the same style. Add tests/test_elf.c (own main, style of tests/test_codegen.c): ELF and program header fields, section layout and offsets, fixup resolution values, explicit error on anything section 7 does not define. Acceptance: build.sh builds clean; build.sh test mode runs test_elf.c and all existing tests still pass; the writer implements section 7 only, zero dependencies, no hidden behavior.

## Backlog
Context upkeep after this batch: append the T13 and T14 outcomes to LOG.md, remove done items from BACKLOG.md, refresh the stale Pending line in PROJECT.md status (still says "Pending: AST design and lexer").
Wire the Linux target into src/main.c; end-to-end host run checked by exit code per docs/testing.md.