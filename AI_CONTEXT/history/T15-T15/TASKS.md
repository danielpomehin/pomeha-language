## T15 Wire Linux target into main.c, first ELF run
Files: src/main.c, tests/linux_main.pomeha (new)
Read: docs/backend.md, docs/testing.md, docs/syntax.md, src/codegen.h, tests/uefi_main.pomeha
Do: Extend the build mode of src/main.c with `--target linux`: same parse, sema, codegen pipeline with codegen configured for target_linux, then elf_write and the resulting ELF64 SysV executable written to the output path; explicit error for an unknown target; the `--target uefi` path and dump mode stay unchanged. Create tests/linux_main.pomeha: minimal v0.1 program per docs/testing.md whose fn main() -> i32 returns the Linux exit-code value specified there, computed at run time so it cannot be constant-folded, expected value stated in a comment (style of tests/uefi_main.pomeha). Acceptance: build.sh test mode passes; `build/pomeha --target linux tests/linux_main.pomeha` produces an ELF64 SysV executable that, run on the host, exits with the value specified in docs/testing.md; `build/pomeha --target uefi tests/uefi_main.pomeha` still builds the same image as before.

## Backlog
Context upkeep after this batch: append the T13, T14 and T15 outcomes to LOG.md, remove done items from BACKLOG.md, refresh the stale Pending line in PROJECT.md status (still says "Pending: AST design and lexer").
Optional: tools/linux_check.sh (new) to automate the Linux exit-code check, mirroring tools/uefi_check.sh.
Next planning run picks the post-pipeline milestone from PROJECT.md goals (self-hosting or first pomeha OS code); nothing else is queued.