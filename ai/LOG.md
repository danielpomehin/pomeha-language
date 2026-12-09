T1 Language syntax v0.1
T2 Compiler pipeline and module layout
T3 Backend strategy
T4 Build script and test approach
T5 Review and lock the four design docs (v0.1, 2026-12-05)
T6 AST node layout and memory model
T7 Sync README.md with the locked v0.1 docs
T8 Lexer implementation with unit tests
T9 Parser with AST dump and unit tests
T10 Semantic analysis stage with unit tests
T11 Wire the sema stage into src/main.c
T12 Backend: x86_64 codegen and PE32+ writer for UEFI
T13 Wire UEFI target into main.c, first .efi verified
T14 ELF64 SysV writer with host unit tests
T15 Wire Linux target into main.c, first ELF run
T16 Linux integration check script
T17 Self-hosting design and porting plan
T18 Consolidate selfhosting decisions for user review
T19 Refresh README.md implementation status
T20 Record D1-D8 outcomes in selfhosting.md
T21 Addition A1 struct: syntax v0.2 and C implementation
T22 Linux entry stub: emit exit_group
T23 A2 union: syntax spec v0.3
T24 Codegen: nested struct literals and array-of-struct literals
T25 Union keyword in the lexer
T26 Union AST design in ast.md
T27 size_of(T) spec, syntax v0.4
T28 Union parser
T29 Codegen tests for nested struct literals
T30 Union parser unit tests
T31 Union sema design in sema.h
T32 Union codegen design in codegen.h
T33 Union sema implementation
T34 Union sema tests
T35 Union codegen implementation
T36 Union codegen tests
T37 Union corpus programs and check script
T38 size_of parser and AST v0.4
T39 size_of sema checks
T40 size_of codegen fold
T41 size_of parser tests
T42 size_of sema tests
T43 size_of codegen tests
T44 size_of corpus and check
T45 Stack-argument passing fix: outgoing call area at the frame bottom, callee reads above its frame, calls inside struct and array literals sized; corpus a4_call_args
T46 Constant range: 512-bit limit enforced in sema with a positioned error, signed-overflow check in codegen big_add, zeroed limbs in sema Big values; corpus a5_const_wide
T47 pe_write .reloc fix: DIR64 site index reset, sites sorted ascending, cap guard; tests/test_pe.c
T48 Bounded print_type in main.c
T49 docs/testing.md to the real test layout
T50 Parser: per-block statement count stops at the block end (linear AST memory), nesting and chain limits (128), no trailing comma in parameters, dispatch error lists union; tests
T51 Composite fields and members align to 8 per syntax.md 4.6/4.7; corpus a6_composite_align
T52 Corpus check runs every a[2-9]_*.pomeha; header comments of test files updated
T53 README to v0.4
T54 docs/architecture.md section 2 to the real module layout
T55 Remove dead cg_union_field
T56 Stack-argument byte-pattern unit tests (files: tests/test_codegen_stack.c)
T57 Composite-alignment byte-pattern unit tests (files: tests/test_codegen_align.c)
T58 UEFI runtime check for stack args and alignment (files: tests/uefi_main.pomeha, tools/uefi_check.sh)
T59 Split codegen.c: layout area out (files: src/codegen.c, src/codegen_internal.h, src/codegen_layout.c)
T60 Split sema.c: layout area out (files: src/sema.c, src/sema_internal.h, src/sema_layout.c)
T61 Codegen consumes sema layout facts (files: src/codegen_layout.c, docs/backend.md, src/codegen.h, src/main.c)
T62 Composite overflow checks in sema (files: src/sema_layout.c, tests/test_sema_limits.c, tools/limits_check.sh)
T63 --dump-ast deep-type regression (files: tools/dumpast_check.sh)
T64 Document composite overflow rejection (files: docs/syntax.md)
T65 Split the oversized files (hand fix, outside waves): codegen.c into enc/fold/scan/expr/stmt, sema.c into big/const/names/expr/stmt, parser.c into parser.c+parser_expr.c, and the oversized test files into per-area files (files: src/, tests/, docs/architecture.md, ai/summaries/T65-s1.txt, ai/INDEX.md)
