Context upkeep after this batch: append T16 and T17 outcomes to LOG.md, refresh the stale Pending line in PROJECT.md status, drop done items from BACKLOG.md.
Review docs/selfhosting.md with the user; settle proposed language additions against priorities 1-2; bump docs/syntax.md to v0.2 only if additions are accepted.
Port the lexer module to pomeha per docs/selfhosting.md with host unit tests and a bootstrap check against the C compiler.
Continue porting in dependency order: parser, sema, codegen, pe/elf writers, main driver; verify each against C-compiler output.
Switch build.sh to the self-hosted compiler once it reproduces both targets; retire the C compiler.
OS work starts as a separate project with its own repository and context; this repo only ships the compiler and its docs.
