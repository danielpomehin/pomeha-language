## T56 Stack-argument byte-pattern unit tests
Files: tests/test_codegen_stack.c (new)
Read: src/lexer.h, src/parser.h, src/sema.h, src/codegen.h
Do: Create tests/test_codegen_stack.c with its own main (build.sh test picks up tests/test_*.c automatically). Drive the pipeline from small in-memory source strings through the entry points documented in the listed headers, for both targets (uefi and linux descriptors), and assert exact byte patterns for stack-argument placement: a call with 5+ parameters writes outgoing arguments to the outgoing area at the frame bottom, and a callee with 5+ parameters reads its stack arguments at frame + stack_arg_base. Every check must fail on a byte mismatch.
Check: -

## T57 Composite-alignment byte-pattern unit tests
Files: tests/test_codegen_align.c (new)
Read: src/lexer.h, src/parser.h, src/sema.h, src/codegen.h
Do: Create tests/test_codegen_align.c with its own main, same harness pattern as the stack-argument tests. For both targets, assert byte patterns and emitted field offsets showing that struct and union fields and members align to 8 per docs/syntax.md 4.6/4.7, including address-difference style checks like corpus a6_composite_align. Every check must fail on a mismatch.
Check: -

## T58 UEFI runtime check for stack args and alignment
Files: tests/uefi_main.pomeha, tools/uefi_check.sh
Read: docs/testing.md, tests/selfhost/corpus/a4_call_args.pomeha, tests/selfhost/corpus/a6_composite_align.pomeha
Do: Extend tests/uefi_main.pomeha: after the existing 42-store, call a function with 5+ parameters (UEFI passes only 4 in registers) and a composite-field alignment case computed at run time, storing derived results at additional fixed addresses documented in comments. Extend tools/uefi_check.sh to pmemsave-poll and byte-compare the new addresses following the existing pattern.
Check: -

## T59 Split codegen.c: layout area out
Files: src/codegen.c, src/codegen_internal.h (new), src/codegen_layout.c (new)
Read: docs/architecture.md, src/codegen.h
Do: Split the composite layout area out of src/codegen.c: move cg_member_layout, cg_union_size, cg_union_align and ty_of_ast verbatim into src/codegen_layout.c; shared file-static internals go through src/codegen_internal.h. src/codegen.h stays unchanged and all emitted bytes stay identical; build.sh picks the new file up via the src/*.c glob. Later tasks rely on codegen_layout.c holding exactly those functions.
Check: -

## T60 Split sema.c: layout area out
Files: src/sema.c, src/sema_internal.h (new), src/sema_layout.c (new)
Read: docs/architecture.md, src/sema.h
Do: Split the composite layout area out of src/sema.c: move struct and union resolution, layout-fact recording, the composite field-offset accumulation and the union size computation into src/sema_layout.c; shared file-static internals go through src/sema_internal.h. src/sema.h stays unchanged and all behavior stays identical. Later tasks rely on the offset accumulation and union size computation living in sema_layout.c.
Check: -

