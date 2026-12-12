Status: locked v0.1 (2026-12-05); sections 2-4 brought in line with the implemented src/ layout (2026-12-08)

# pomeha compiler architecture

Decision record for T2. Decides: the compiler pipeline, the `src/` module layout, the error reporting style, and the internal target abstraction. Everything syntax-specific (token structures, AST data structures, type rules) is explicitly out of scope here and follows syntax v0.1.

## 1. Pipeline

Fixed stage order, one pass per stage, no backtracking. Exactly four stages; input loading and image writing are IO around them, not stages.

```
input .pomeha file
   |   source.c: whole file into one memory buffer          (IO, not a stage)
   v
[1 lexer]     bytes -> token stream (line/column tracked here)
   v
[2 parser]    tokens -> syntax tree
   v
[3 semantic]  validates the tree, records the facts codegen needs; checks only, never rewrites
   v
[4 codegen]   checked program -> x86_64 machine code bytes
   v
target_uefi.c / target_linux.c: container writer assembles PE32+ or ELF64 and writes the image   (IO, not a stage)
```

Rules:

- Stage N+1 runs only when stage N finished with zero diagnostics. There is no path from a failed stage to a later stage.
- Stages exchange data only through their headers, in this order; no stage reads another stage's internals.
- No optimizer in v0. A future optimization pass slots between semantic and codegen without changing any stage contract.
- The output image is written once, at the very end, and only on full success; a failed run leaves no output file.
- After stage 4 the backend finishes the image per docs/backend.md §2: section layout, one fixup patch pass, container serialization. These are backend steps after the pipeline, not stages.
- Zero third-party dependencies at every stage: no libraries, no assembler, no external linker, no other-language tooling. The compiler emits machine code bytes and image containers itself.

## 2. src/ module layout

Rule: one C file per pipeline stage; shared declarations in headers. The layout below is what exists in src/ today (status: implemented through v0.4). The first design planned separate diag, source, common and target modules; they were folded into the files named in the notes, and the self-hosting split in docs/selfhosting.md §4 still lists them as the future pomeha module boundaries.

| File | Responsibility |
| --- | --- |
| src/main.c | entry point and the CLI: `--dump-ast FILE`, `--target uefi\|linux FILE -o PATH` (all required, no defaults); reads the input, runs the stages in order, prints the one diagnostic, writes the image, sets the exit code |
| src/lexer.h | lexer interface and token structures; also the fixed-width integer typedefs (`u8 u16 u32 u64`) |
| src/lexer.c | stage 1: bytes -> token stream; owns line/column tracking |
| src/parser.h | AST node types (docs/ast.md), the `Arena`, the parser interface, and the depth limits `PARSER_MAX_NEST` / `PARSER_MAX_CHAIN` |
| src/parser.c | stage 2 core: arena and token memory, name tables, error helpers, the token cursor, statements and declarations, parse_program, parser_init/parser_run |
| src/parser_expr.c | stage 2: the type grammar and the §8.1 expression ladder (unary/postfix, calls, array/struct literals, size_of, lvalue rule, const-initializer check); shares parser_internal.h |
| src/parser_internal.h | stage 2 internal header: the parser.c/parser_expr.c shared internals; parser.h stays the only public contract |
| src/sema.h | semantic interface consumed by codegen |
| src/sema.c | stage 3 core: message and type helpers, check_type, sema_check_size_of, sema_init/sema_run; checks only, never rewrites, never infers |
| src/sema_big.c | stage 3: unbounded big-integer arithmetic (512-bit-class magnitude limbs) behind the constant folder |
| src/sema_const.c | stage 3: compile-time constant evaluation (§8.6 L3) through sema_big.c |
| src/sema_names.c | stage 3: name resolution (locals/tops) and the §4.7 union literal and member checks |
| src/sema_expr.c | stage 3: type_expr — the expression typing rules |
| src/sema_stmt.c | stage 3: statement walking, termination rules, global initializer checks, walk_decl |
| src/sema_internal.h | stage 3 internal header: shared helpers and the cross-file prototypes; sema.h stays the only public contract |
| src/codegen.h | stage 4 interface: checked program + Target -> machine code buffer; also the `Target` descriptor type (section 4) and the writer interfaces |
| src/codegen.c | stage 4 core: state blocks (sections, fixups, labels, tables), fail, codegen_init/codegen_run; target-agnostic by construction |
| src/codegen_enc.c | stage 4: the table-driven x86_64 encoder, one helper per instruction form (backend.md §3.1) |
| src/codegen_fold.c | stage 4: 512-bit big-integer arithmetic and compile-time constant folding (§8.6 L3, §8.8) |
| src/codegen_scan.c | stage 4: pass-1 collection, name lookup, the derived type views and the slot/frame pre-pass (backend.md §4) |
| src/codegen_expr.c | stage 4: expression emission — values, addresses, calls, composite literal stores |
| src/codegen_stmt.c | stage 4: statement/function emission, global initializers, the entry stub |
| src/codegen_internal.h | stage 4 internal header: shared state type and cross-file prototypes; codegen.h stays the only public contract |
| src/pe.c | UEFI x86_64: the `target_uefi` descriptor, PE32+ image writer, the `.reloc` section, UEFI startup contract |
| src/elf.c | Linux x86_64: the `target_linux` descriptor, ELF64 image writer, raw-syscall startup contract |

Notes:

- Where the original design differs: src/common.h (typedefs and `Arena`) lives in lexer.h and parser.h; `src/diag.*` is replaced by each stage's single sticky first error (`err_msg`, `err_line`, `err_col`) printed by main.c (section 3); `src/source.*` is the file read in main.c; `src/target.*` is the `Target` type in codegen.h and target_uefi.c and target_linux.c are pe.c and elf.c (descriptor and writer together); the choice by name is the `--target` dispatch in main.c; `src/semantic.*` is named sema.*; the AST types are in parser.h, there is no ast.h.
- Host contact is confined to main.c (read input, write output, stderr, process exit). The stage sources call no C library function with an effect on the host; they use `<stdint.h>`/`<stddef.h>` types and plain memory operations on static buffers. The writers serialize in memory only.
- Capacities are static and explicit (docs/ast.md §10): arenas and tables are fixed-size, and exhausting one is a diagnostic, never a silent limit. Tree depth is bounded by the parser (128 nested constructs, 128 links per operator chain) so the recursive stages 3 and 4 cannot overflow the host stack.
- Per-stage tests: tests/test_lexer.c, test_parser.c, test_parser_expr.c, test_parser_errors.c, test_parser_union.c, test_sema.c, test_sema_valid.c, test_sema_structs.c, test_sema_unions.c, test_sema_sizeof.c, test_sema_limits.c, test_codegen_expr.c, test_codegen_comp.c, test_codegen_union.c, test_codegen_sizeof.c, test_codegen_stack.c, test_codegen_align.c, test_elf.c, test_pe.c (docs/testing.md).

## 3. Error reporting

- One funnel: every stage records its one first error (message and position) and stops; main.c is the only place that prints it. Stages never print anything themselves.
- Format on stderr: `<file>:<line>:<col>: error: <message>`. Failures without a source location (CLI usage, IO) use the same funnel with the location omitted.
- Fail fast: the first diagnostic aborts the compiler immediately with exit code 1. One failed run produces exactly one diagnostic.
- No recovery of any kind: no warnings, no notes, no hints, no retries, no defaults, no assumptions, no best-effort modes. A stage never corrects or guesses input on behalf of the user; if the compiler cannot proceed with certainty, that is an error.
- Exit codes: 0 success, 1 any failure (diagnostic, IO, usage). No other codes exist.
- Success prints nothing; stdout is never used.

## 4. Target abstraction

Goal: the same codegen serves the two targets, stated identically in the design docs: first target UEFI x86_64 (PE32+), second Linux x86_64 (ELF64).

Design: the stage 4 files own all x86_64 instruction selection and encoding (codegen_enc.c) and never branch on the active target. They read ABI facts from a const Target descriptor (codegen.h) and call that descriptor's container writers. Adding a target means adding one descriptor plus one container writer file; the stage 4 files and every other stage stay unchanged.

Descriptor contents:

| Part | Purpose | uefi | linux |
| --- | --- | --- | --- |
| name | explicit CLI selection (`--target`) | uefi | linux |
| argument registers, in order | integer argument passing | RCX, RDX, R8, R9 | RDI, RSI, RDX, RCX, R8, R9 |
| return register | integer return value | RAX | RAX |
| callee-saved set | registers codegen preserves across calls | RBX, RDI, RSI, R12-R15 | RBX, R12-R15 |
| stack alignment | alignment codegen must keep | 16 bytes | 16 bytes |
| home space | caller-provided slots for register arguments | 32 bytes (MS x64 shadow space) | 0 |
| container | image format the writer emits | PE32+ EFI application (.efi) | ELF64 static executable, no interpreter |
| entry contract | state at the entry point | ImageHandle in RCX, SystemTable in RDX, called by firmware | kernel ABI at process start: argc/argv/envp on the stack |
| OS services | what the emitted startup stub uses | none: the stub only calls the entry and returns | one raw kernel syscall: exit_group |

Rules:

- pe.c and elf.c each hold one descriptor and one writer and never reference each other; only main.c knows both (the `--target` dispatch).
- There is no default target: a run without an explicit `--target` is an error (explicitness over convenience).
- RSP is managed by prologue/epilogue only. SIMD/XMM handling is not decided here; it will be carried in the descriptor the same way once needed.
- Each target owns its startup contract; the entry sequence it requires is emitted from the descriptor, not hardcoded in the codegen files.
- Machine code lives in per-section growable byte buffers owned by the codegen stage files; the container writers turn the sections into PE or ELF images. The byte-level container layout is decided in docs/backend.md (§6, §7) and implemented in pe.c and elf.c.

## 5. Self-hosting path (note only)

The C compiler is temporary; the long-term path is a compiler written in pomeha. Two rules are kept now, nothing more:

- The src/ layout mirrors the pipeline one-to-one, so the future pomeha compiler can adopt the same structure file-for-file.
- The C sources use only facilities the self-hosted compiler can eventually replicate: no third-party code, no heavyweight host reliance.

No bootstrap tooling, no self-hosting features, and no design effort are spent now.

## 6. Explicitly deferred

- AST data structures (src/ast.h): next design task; unblocked by the v0.1 doc lock.
- Token definitions (lexer.h contents): fixed by docs/syntax.md; written with the lexer.
- Semantic rule set and type system: language design tasks, not architecture.
- Optimization passes: absent in v0; would slot between semantic and codegen.
- Byte-level PE32+/ELF64 layout and startup stubs: decided in docs/backend.md §6-§7; implemented inside the target files.

## Source file layout

A large module `X` is several files `src/X_<first function>.c` sharing `src/X_priv.h`
(types, constant tables, prototypes of everything the parts share). Files stay within
300 lines and 16 000 bytes.
