Status: locked v0.1 (2026-12-05)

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

Rule: exactly one C file per pipeline stage; shared declarations in headers; the small non-stage helpers (entry, diagnostics, input, targets) each get their own file.

| File | Responsibility |
| --- | --- |
| src/main.c | entry point: parses the explicit CLI (`--target NAME`, input paths, `-o PATH`; all required, no defaults), runs the stages in order, sets the exit code |
| src/common.h | shared constants: stage ids, exit codes, target names, fixed-width integer typedefs |
| src/diag.h | diagnostic interface: the only way any stage reports failure |
| src/diag.c | diagnostic implementation: single format, stderr, fail-fast abort |
| src/source.h | interface of the loaded input: file name, bytes, length |
| src/source.c | reads the whole `.pomeha` file into one buffer; the compiler's only input contact point |
| src/lexer.h | lexer interface consumed by the parser; token structures are defined here with syntax v0.1 |
| src/lexer.c | stage 1: bytes -> token stream; owns line/column tracking |
| src/parser.h | parser interface consumed by semantic; will expose the AST types once src/ast.h exists |
| src/parser.c | stage 2: token stream -> syntax tree; structural validation only |
| src/semantic.h | semantic interface consumed by codegen |
| src/semantic.c | stage 3: validation plus the facts codegen needs; checks only, never rewrites, never infers |
| src/codegen.h | codegen interface: checked program + Target -> machine code buffer |
| src/codegen.c | stage 4: all x86_64 instruction selection and encoding; target-agnostic by construction |
| src/target.h | the Target descriptor: ABI facts plus container writer interface (section 4) |
| src/target.c | registry: target name -> descriptor; the only file that knows both target files exist |
| src/target_uefi.c | UEFI x86_64: descriptor values + PE32+ image writer + UEFI startup contract |
| src/target_linux.c | Linux x86_64: descriptor values + ELF64 writer + raw-syscall startup contract |

Notes:

- `src/ast.h` does not exist yet. It is added when the AST is designed (next design task; the syntax v0.1 lock unblocks it). No file above may depend on its contents; until then parser.h exposes only the parse entry point.
- Token structures are syntax v0.1 material too and land in lexer.h; nothing else in the layout changes when they are defined.
- Host contact is confined to four files: source.c (read input), target_uefi.c / target_linux.c (write output), diag.c (stderr), main.c (process exit). The compiler sources call no C library and no third-party code; the exact OS-level mechanism inside these files is fixed at implementation time and cannot leak into the pipeline or the targets.

## 3. Error reporting

- One funnel: every failure in every stage is reported through diag.h. Stages never print anything themselves.
- Format on stderr: `<file>:<line>:<col>: error: <message>`. Failures without a source location (CLI usage, IO) use the same funnel with the location omitted.
- Fail fast: the first diagnostic aborts the compiler immediately with exit code 1. One failed run produces exactly one diagnostic.
- No recovery of any kind: no warnings, no notes, no hints, no retries, no defaults, no assumptions, no best-effort modes. A stage never corrects or guesses input on behalf of the user; if the compiler cannot proceed with certainty, that is an error.
- Exit codes: 0 success, 1 any failure (diagnostic, IO, usage). No other codes exist.
- Success prints nothing; stdout is never used.

## 4. Target abstraction

Goal: the same codegen serves the two targets, stated identically in the design docs: first target UEFI x86_64 (PE32+), second Linux x86_64 (ELF64).

Design: codegen.c owns all x86_64 instruction selection and encoding and never branches on the active target. It reads ABI facts from a const Target descriptor (src/target.h) and calls that descriptor's container writers. Adding a target means adding one descriptor plus one container writer file; codegen.c and every other stage stay unchanged.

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

- target.c holds the two descriptors and `target_by_name()`; no other file references both target files.
- There is no default target: a run without an explicit `--target` is an error (explicitness over convenience).
- RSP is managed by prologue/epilogue only. SIMD/XMM handling is not decided here; it will be carried in the descriptor the same way once needed.
- Each target owns its startup contract; the entry sequence it requires is emitted from the descriptor, not hardcoded in codegen.c.
- Machine code lives in per-section growable byte buffers in codegen.c; the container writers turn the sections into PE or ELF images. The byte-level container layout is decided in docs/backend.md (§6, §7) and implemented inside the target files.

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
