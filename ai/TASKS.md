# Wave 1

## T84 Split tests/test_codegen.c (91 KB)
Files: tests/test_codegen.c, tests/test_codegen_split1.c (new)
Read:
Do: move ONE cohesive group of functions (one theme: by name prefix or purpose) from tests/test_codegen.c into tests/test_codegen_split1.c. Delete the moved bodies from tests/test_codegen.c; give tests/test_codegen_split1.c the #includes it needs; add declarations to the shared header if needed. Pure code motion: no behavior change, everything keeps compiling. The goal is tests/test_codegen.c under 30 KB eventually; several Split tasks are fine.
Check: -


# Wave 2

## T77 Remove the areas owned by the per-area files from tests/test_codegen.c
Files: tests/test_codegen.c
Read: tests/test_codegen_expr.c
Do: Finish the T65 split. Remove from tests/test_codegen.c the test areas that the per-area suites own: test_rich, test_fold, test_narrow (tests/test_codegen_expr.c), test_struct, test_nest, test_arr (tests/test_codegen_comp.c), test_union, test_union_mix, test_union_facts (tests/test_codegen_union.c), test_size_of (tests/test_codegen_sizeof.c), each together with its *_SRC constant, and then every helper left unused (find_bytes, count_op, scan_zero_stores, and any AST builder only the removed tests called). Keep: the header comment (add one line saying the per-area suites live in tests/test_codegen_*.c), the shared harness, builders and fixup/byte helpers still used by test_min, MIN_SRC/test_min itself (it stays as the only unit-level codegen-to-pe_write end-to-end check: PE headers, sections, fixups; test_pe.c exercises pe_write only synthetically and the per-area files link the backend without pe_write image checks), and main calling only what remains. Guard: verify tests/test_codegen_expr.c really contains tests named test_min, test_rich, test_fold, test_narrow; if any of them is missing, stop and report instead of deleting. The file must end well under 64 KB and all remaining tests must pass.
Check: -

## T78 Harden the tests/test_elf.c harness
Files: tests/test_elf.c
Read: -
Do: Apply the fail-fast harness hardening from backlog item 3 to tests/test_elf.c: every node/buffer pool allocation helper in the file becomes bounds-checked (clear diagnostic and fail on exhaustion instead of silent corruption), and the source-pattern offset helper (pos_of or its equivalent in this file) fails fast when the pattern does not occur, instead of returning a wrong offset. No test expectations change; all tests keep passing.
Check: -

## T79 Record the host-driver exception and the v1.0.0 milestone in PROJECT.md
Files: ai/PROJECT.md
Read: -
Do: In the Key decisions section of ai/PROJECT.md append exactly two bullets: "- Settled with the user 2026-12-09: main.c stays C as the host CLI driver and is exempt from the self-hosting port; the rest of the compiler is the port surface." and "- v1.0.0 milestone: A4 syscall shipped (syntax v0.5, implementation, tests, corpus), self-hosting Phase B flip done, cleanup pass, then tag v1.0.0." Change nothing else in the file.
Check: -

# Wave 3

## T80 Harden the tests/test_codegen.c harness
Files: tests/test_codegen.c
Read: -
Do: Second half of backlog item 3, after T77: in tests/test_codegen.c make every static-pool allocation helper (ex, st, blk, fld, finit and the other node constructors over the exprs/stmts/blocks/params/fields/finits/decls/types pools) fail fast with a clear message when its pool is exhausted, and make soff fail fast when the pattern does not occur in t_src instead of returning a slice from a wrong offset. No test expectation changes; all tests keep passing. Relies on T77 (works on the shrunken file).
Check: -

## T81 Sorted top-level name lookup in sema
Files: src/sema_names.c, src/sema.c
Read: src/sema_internal.h
Do: Remove the O(n^2) growth of the top-level binding lookup (backlog item 4, first step): in src/sema_names.c back sm_top_lookup with a sorted index (one array of the existing top-binding entries sorted by name, allocated from the sema arena) and binary search. Build the index once after the top-level declaration pass completes and before pass-2 walking starts; the exact build point is in sema_run's flow in src/sema.c between the declaration pass and the walk driver. Lookup results must be identical for every existing test (top names are unique, duplicates are rejected earlier); local lookups, shadowing and error behavior unchanged.
Check: -

## T82 Sorted name-table lookup in the parser
Files: src/parser.c, src/parser.h, src/parser_internal.h
Read: -
Do: Remove the linear per-identifier name-table lookup in src/parser.c (backlog item 4, second step): replace it with a sorted index plus binary search (planner decision: no hash table, minimal memory per priority 1), built by the table owner at the point where the code already holds the full name set; confirm the exact build point from src/parser.c itself. Behavior identical: same interning and dedup results, same spans, all parser tests keep passing. If the lookup is not structured as described, stop and report what you found instead of forcing the change.
Check: -

## T83 Reference baseline generator for the corpus
Files: tools/gen_reference.sh (new), docs/testing.md
Read: tools/corpus_check.sh
Do: First half of backlog item 6: create tools/gen_reference.sh, which builds the compiler via build.sh, then for every tests/selfhost/corpus/a[2-9]_*.pomeha and tests/linux_main.pomeha compiles with --target linux, runs the binary, and writes tests/selfhost/reference/<name>.log holding the program's stderr and exit code (create the directory); stop with a nonzero exit on any compile or run failure; use the same compile invocation style as tools/corpus_check.sh. UEFI image baselines are out of scope here (they stay in Backlog). Document the script in docs/testing.md where the tools are listed.
Check: sh tools/gen_reference.sh

## Backlog
- Wire tools/asan_check.sh into tools/check.sh once its run is clean; fix any sanitizer findings it reports.
- Clean -Wconversion warnings outside stage 4 if the flag added to build.sh surfaced any.
- UEFI image baselines in tests/selfhost/reference/ (second half of the reference work).
- Follow-up profiling after T81/T82: if any O(n^2) path remains (for example per-block name ranges), plan the next lookup or range task.
- A4 syscall (syntax v0.5, implementation, tests, corpus) using docs/uefi_runtime.md, then the self-hosting porting steps, Phase B flip, cleanup, tag v1.0.0.
