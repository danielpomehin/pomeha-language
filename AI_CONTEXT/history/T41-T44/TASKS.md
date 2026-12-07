## T41 size_of parser tests
Files: tests/test_parser.c
Read: docs/syntax.md, src/parser.h
Do: Add parser unit tests for size_of per §8.8: every operand form §8.8 allows parses to the T38 node; every parser rejection with exact message and span, following the existing test style and helpers.
Check: -

## T42 size_of sema tests
Files: tests/test_sema.c
Read: docs/syntax.md, src/parser.h, src/sema.h
Do: Add sema unit tests for size_of per §8.8: accept paths for every valid operand kind and rejection paths for every §8.8-forbidden case with exact span and message, following the existing test_structs/test_unions style.
Check: -

## T43 size_of codegen tests
Files: tests/test_codegen.c
Read: docs/syntax.md, src/parser.h, src/codegen.h
Do: Add codegen unit tests for size_of on both targets: folded byte patterns for primitive, pointer, array, struct, union and nested operand sizes per §4.6, §4.7 and §8.8, following the existing fold/narrow test style.
Check: -

## T44 size_of corpus and check
Files: tools/corpus_check.sh, tests/selfhost/corpus/a3_sizeof.pomeha (new)
Read: docs/syntax.md, docs/testing.md, tests/selfhost/corpus/a1_struct_layout.pomeha
Do: Add a3_sizeof.pomeha: compute sizes with size_of for primitives, pointers, arrays, structs and unions per §8.8 and exit 0 only when every value matches the expected comment (a1_struct_layout style). Extend tools/corpus_check.sh to compile a3_* files for uefi and linux and run the Linux one like a2_*.
Check: sh tools/corpus_check.sh

