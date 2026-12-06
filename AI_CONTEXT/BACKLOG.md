Context upkeep after this batch: append the T11 and T12 outcomes to LOG.md, remove done items from BACKLOG.md, refresh the stale Pending line in PROJECT.md status (still says "Pending: AST design and lexer").
Wire codegen and the PE writer into src/main.c; first runnable .efi verified in QEMU+OVMF with the pmemsave result-address check per docs/testing.md.
ELF64 SysV writer for the Linux target with host unit tests (docs/backend.md section 7).
Wire the Linux target into src/main.c; end-to-end host run checked by exit code per docs/testing.md.
