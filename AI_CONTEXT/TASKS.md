# Wave 1

## T45 Stack-argument passing fix
Files: src/codegen.c
Read: docs/backend.md
Do: emit_fn reads incoming stack args at [rsp + frame + stack_arg_base + 8k]; emit_call places outgoing stack args where the callee reads them per backend.md §4 frame layout (outgoing area first); scan_calls also descends into calls nested in struct and array-literal initializers. Acceptance: generated code passes more than 6 integer/pointer arguments correctly on both targets; register-only calls unchanged.
Check: -

## T46 big_add/big_sub overflow detection
Files: src/sema.c, tests/test_sema.c
Read: -
Do: big_add and big_sub detect results outside the 512-bit two's-complement range: compare carry out of bit 511 with the result's sign bit, or reuse the upper-half sign-extension check big_shl/big_mul already use, and report a diagnostic instead of wrapping. Add test_sema.c cases: boundary values at bit 511, one-step overflow in both directions, negative operands.
Check: -

## T47 pe_write .reloc fix with unit tests
Files: src/pe.c, tests/test_pe.c (new)
Read: docs/backend.md, tests/test_elf.c
Do: pe_write resets the ABS64 site index before the fixup pass and errors instead of skipping when sites exceed PE_SITE_CAP, so .reloc holds exactly the live sites with the correct size. tests/test_pe.c mirrors the test_elf.c harness: synthesize an FX_ABS64 fixup, assert .reloc contents and data directory 5, cover both error paths.
Check: -

## T48 Bounded print_type in main.c
Files: src/main.c
Read: docs/architecture.md
Do: print_type must not strcat into a fixed char[128]: bound every append (length cap with an explicit truncation, or dynamically sized buffer) so deep-but-valid types cannot overrun in --dump-ast. Acceptance: a deeply nested composite type dumps fully or fails with a clean diagnostic, never a buffer overrun.
Check: -

## T49 docs/testing.md to the real test layout
Files: docs/testing.md
Read: build.sh, tools/check.sh
Do: docs/testing.md states the real layout: flat tests/test_*.c host unit tests, samples tests/linux_main.pomeha and tests/uefi_main.pomeha, corpus tests/selfhost/corpus/, and build.sh's rule of compiling each test with all src/*.c except main.c. Keep the locked v0.1 layer structure; update only facts that are wrong.
Check: -

# Wave 2

## T50 Stack-argument unit tests
Files: tests/test_codegen.c
Read: docs/backend.md
Do: unit tests for the fixed stack-argument passing: programs with more than 6 integer/pointer arguments, calls nested in struct and array-literal initializers, incoming and outgoing offsets per backend.md §4, byte-pattern assertions on both targets. Relies on wave 1 T45's emit_fn/emit_call/scan_calls fix in src/codegen.c.
Check: -

## T51 Fold fit diagnostic in codegen
Files: src/codegen.c
Read: docs/syntax.md
Do: fold_imm and emit_const_data reject folded constants that do not fit the expected type per syntax.md §8.6 L3 and §6.3, reporting a diagnostic and failing the build, never silently truncating; applies on both targets and to every folded context (initializers, size_of operands, array sizes).
Check: -

## T52 a1 corpus errors automation
Files: tools/corpus_check.sh, tests/selfhost/corpus/a1_struct_errors.pomeha
Read: -
Do: mark all 11 cases in a1_struct_errors.pomeha with stable delimiters ("// --- case N ---" blocks, expected stderr in a "// expect:" block), all commented so the script activates one at a time. tools/corpus_check.sh additionally compiles the a1_* positive programs (decl, layout, nested) for uefi and linux requiring exit 0, and for each error case extracts it, compiles for linux, and compares stderr exactly.
Check: sh tools/corpus_check.sh

## T53 README.md to v0.4
Files: README.md
Read: docs/testing.md
Do: README matches v0.4: language summary (23 reserved words including union; struct, union, size_of), implementation status (all four stages, PE32+ and ELF64 writers, corpus), the full docs/tests/tools layout per wave 1 T49's docs/testing.md, and the globals line reworded to "no .bss; composite padding and unwritten union bytes are baked into the image as 0 per syntax.md §4.6/§4.7". Relies on wave 1 T49's docs/testing.md.
Check: -

## T54 architecture.md §2 and codegen.h deviations
Files: docs/architecture.md, src/codegen.h
Read: src/main.c
Do: docs/architecture.md §2 lists the real modules (lexer.c, parser.c, sema.c, codegen.c, pe.c, elf.c, main.c — no diag/source/common files) with the stage wiring as in main.c. In codegen.h, extend the T12 deviation note with the remaining deviations: stage 4 recomputes composite layout instead of consuming sema's facts, and the cg_union_field contract mismatch.
Check: -

# Wave 3

## T55 Composite-field alignment per spec
Files: src/codegen.c, tests/selfhost/corpus/a3_sizeof.pomeha
Read: docs/syntax.md
Do: composite fields (struct-, union- and array-of-composite) align to 8 per syntax.md §4.6 and ast.md §7.1 in codegen's ty_of_ast/cg_member_layout; size_of, strides and field offsets follow the same rule. Recompute the 30 checks in tests/selfhost/corpus/a3_sizeof.pomeha under the rule and update any changed expectations. Relies on T45/T51 codegen.c edits (same file, later waves); nothing else from waves 1-2.
Check: sh tools/corpus_check.sh

## Backlog
- Make codegen consume sema's recorded layout facts (sema.h rows) instead of recomputing layout in stage 4, after the composite-alignment rule settles, and record the choice in docs/backend.md.
- Decide and document the evaluation order of assignment-target address computation vs the right side in syntax.md §8.3, and make ST_ASSIGN emission follow it.
- Remove cg_union_field or make the EX_FIELD path actually route through it, so codegen.h's union contract matches one implementation.
- Add an overflow/limit check to ty_of_ast's struct offset accumulation and the union size cast so oversized composites fail fast instead of wrapping u32 offsets.
- parser.c: add an explicit nesting-depth limit in Parser state (parens, prefix operators, lvalue deref chains, array types) that fails with a diagnostic instead of segfaulting.
- parser.c parse_fn_decl: reject a trailing comma in the parameter list exactly like call args, array literals and field lists do.
- parser.c parse_program: update the dispatch error to "'fn', 'let', 'struct' or 'union'" — union is accepted since v0.3.
- sema.c/parser.c: replace linear name lookups and per-list token rescans with sorted or hashed tables and precomputed ranges to remove O(n²) compile-time growth.
- Generate tests/selfhost/reference/ stderr texts and images from the C compiler over the full corpus so the promised stderr/image byte-compare exists for all corpus programs.
- Add deep-nesting tests (deeply nested parens, literals and blocks) for parser and sema, and confirm or add a recursion depth cap that reports a clean error.
- Update the header comments of tests/test_parser.c and tests/test_sema.c from 'syntax.md v0.1' to v0.4 to match their contents and INDEX.md.
- Unit tests in tests/test_codegen.c for the fold fit diagnostic and the composite-field alignment rule once T51/T55 land.
- Harden the test harnesses: bounds-check the static node pools in test_codegen.c and test_elf.c and make soff/pos_of fail an assertion instead of returning offset 0 or dereferencing a NULL strstr result.
- Make tools/test_ai.py setUp assemble a pristine AI_CONTEXT (prompts only) instead of copying the live AI_CONTEXT directory.
- In cmd_next, prefer AI_CONTEXT/patches/merged.patch over the single task patch when merged.patch exists, matching cmd_integrate's choice.
- Merge the plan's Backlog section with the existing AI_CONTEXT/BACKLOG.md content instead of overwriting it in cmd_done and cmd_replan.
- Warn in cmd_index and pack output when files exceed MAX_BYTES and are excluded from archives.
- Align CHANGE_NOTE in tools/ai.py with AI_CONTEXT/README.md's forbidden-word list, add the 20-word check, and run lint_summaries in cmd_next.
- Add tools/test_ai.py cases for replan, the check command, the integrator-merge flow, and multi-part audit chunking.
- PROJECT.md: record the sanctioned host-driver exception for main.c (file IO and formatting until source.c/diag.c land) or restate the zero-C-library rule to match the code.
- Remove the v1.0.0 GitHub-release backlog item or record it in PROJECT.md goals as an explicit user milestone.
- Add a post-self-hosting design task for UEFI-side runtime facilities (console output, memory services via the system table) so the first target has a path to the PROJECT.md end goal.
- A4 syscall: syntax v0.5 spec in docs/syntax.md, then C implementation, unit tests, corpus; Linux-only lowering per selfhosting.md section 2.
- Port runtime.pomeha (step 1) with its harness: syscalls, mmap arenas, file read/write, argv parse.
- Port lexer.pomeha (step 2) with common/diag/source: ported lexer tests plus lexical-error corpus, stderr parity with the C compiler.
- Port ast.pomeha + parser.pomeha (step 3): ported parser tests, AST-shape digest plus stderr parity.
- Port sema.pomeha (step 4): ported sema tests plus semantic-error corpus; decide D5 (u128 vs wide helpers) after reading src/sema.c.
- Port codegen.pomeha (step 5): ported codegen tests, byte-equal instruction/fixup/fold/narrow output.
- Port target_uefi.pomeha (step 6): PE writer plus stub, byte-identical .efi, pmemsave check on uefi_main.pomeha.
- Port target_linux.pomeha (step 7): ELF writer plus stub, byte-identical ELF, exit-42 check on linux_main.pomeha.
- Port main.pomeha (step 8): CLI, wiring, target registry; full-corpus parity on both targets incl. IO-error cases.
- Phase B flip: switch build.sh to the self-hosted builder, pass the fixed-point gate, cc goes to legacy mode.
- Cleanup: remove the C compiler after the transition window.
- Cut tag v1.0.0 and publish the GitHub release with notes — user-set milestone, after self-hosting completes.
