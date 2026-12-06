Context upkeep after the batch: append T16-T18 outcomes to LOG.md, fix the stale Pending line in PROJECT.md status, drop done items from BACKLOG.md.
Apply the user's D-decisions: accepted additions into docs/syntax.md as v0.2 (docs/ast.md too if constructs change), outcomes marked in docs/selfhosting.md.
Port the lexer module to pomeha per docs/selfhosting.md, with host unit tests and a bootstrap check against the C compiler.
Port parser, sema, codegen, pe/elf writers and main driver in dependency order; verify each against C-compiler output.
Switch build.sh to the self-hosted compiler once it reproduces both targets; retire the C compiler.
Start the OS as a separate project with its own repository and context; this repo ships only the compiler and its docs.
