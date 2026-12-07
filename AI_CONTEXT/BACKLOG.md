Make codegen consume sema's recorded layout facts (sema.h rows) instead of recomputing layout in stage 4, after the composite-alignment rule settles, and record the choice in docs/backend.md.
Decide and document the evaluation order of assignment-target address computation vs the right side in syntax.md §8.3, and make ST_ASSIGN emission follow it.
Remove cg_union_field or make the EX_FIELD path actually route through it, so codegen.h's union contract matches one implementation.
Add an overflow/limit check to ty_of_ast's struct offset accumulation and the union size cast so oversized composites fail fast instead of wrapping u32 offsets.
parser.c: add an explicit nesting-depth limit in Parser state (parens, prefix operators, lvalue deref chains, array types) that fails with a diagnostic instead of segfaulting.
parser.c parse_fn_decl: reject a trailing comma in the parameter list exactly like call args, array literals and field lists do.
parser.c parse_program: update the dispatch error to "'fn', 'let', 'struct' or 'union'" — union is accepted since v0.3.
sema.c/parser.c: replace linear name lookups and per-list token rescans with sorted or hashed tables and precomputed ranges to remove O(n²) compile-time growth.
Generate tests/selfhost/reference/ stderr texts and images from the C compiler over the full corpus so the promised stderr/image byte-compare exists for all corpus programs.
Add deep-nesting tests (deeply nested parens, literals and blocks) for parser and sema, and confirm or add a recursion depth cap that reports a clean error.
Update the header comments of tests/test_parser.c and tests/test_sema.c from 'syntax.md v0.1' to v0.4 to match their contents and INDEX.md.
Unit tests in tests/test_codegen.c for the fold fit diagnostic and the composite-field alignment rule once T51/T55 land.
Harden the test harnesses: bounds-check the static node pools in test_codegen.c and test_elf.c and make soff/pos_of fail an assertion instead of returning offset 0 or dereferencing a NULL strstr result.
Make tools/test_ai.py setUp assemble a pristine AI_CONTEXT (prompts only) instead of copying the live AI_CONTEXT directory.
In cmd_next, prefer AI_CONTEXT/patches/merged.patch over the single task patch when merged.patch exists, matching cmd_integrate's choice.
Merge the plan's Backlog section with the existing AI_CONTEXT/BACKLOG.md content instead of overwriting it in cmd_done and cmd_replan.
Warn in cmd_index and pack output when files exceed MAX_BYTES and are excluded from archives.
Align CHANGE_NOTE in tools/ai.py with AI_CONTEXT/README.md's forbidden-word list, add the 20-word check, and run lint_summaries in cmd_next.
Add tools/test_ai.py cases for replan, the check command, the integrator-merge flow, and multi-part audit chunking.
PROJECT.md: record the sanctioned host-driver exception for main.c (file IO and formatting until source.c/diag.c land) or restate the zero-C-library rule to match the code.
Remove the v1.0.0 GitHub-release backlog item or record it in PROJECT.md goals as an explicit user milestone.
Add a post-self-hosting design task for UEFI-side runtime facilities (console output, memory services via the system table) so the first target has a path to the PROJECT.md end goal.
A4 syscall: syntax v0.5 spec in docs/syntax.md, then C implementation, unit tests, corpus; Linux-only lowering per selfhosting.md section 2.
Port runtime.pomeha (step 1) with its harness: syscalls, mmap arenas, file read/write, argv parse.
Port lexer.pomeha (step 2) with common/diag/source: ported lexer tests plus lexical-error corpus, stderr parity with the C compiler.
Port ast.pomeha + parser.pomeha (step 3): ported parser tests, AST-shape digest plus stderr parity.
Port sema.pomeha (step 4): ported sema tests plus semantic-error corpus; decide D5 (u128 vs wide helpers) after reading src/sema.c.
Port codegen.pomeha (step 5): ported codegen tests, byte-equal instruction/fixup/fold/narrow output.
Port target_uefi.pomeha (step 6): PE writer plus stub, byte-identical .efi, pmemsave check on uefi_main.pomeha.
Port target_linux.pomeha (step 7): ELF writer plus stub, byte-identical ELF, exit-42 check on linux_main.pomeha.
Port main.pomeha (step 8): CLI, wiring, target registry; full-corpus parity on both targets incl. IO-error cases.
Phase B flip: switch build.sh to the self-hosted builder, pass the fixed-point gate, cc goes to legacy mode.
Cleanup: remove the C compiler after the transition window.
Cut tag v1.0.0 and publish the GitHub release with notes — user-set milestone, after self-hosting completes.