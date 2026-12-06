Status: draft (2026-12-06); D1–D8 resolved (2026-12-06)

# pomeha — Self-hosting design and porting plan

Decision record for T17. Plans the replacement of the temporary C compiler with a compiler written in pomeha. Sources: docs/syntax.md v0.1 (locked), docs/ast.md (node kinds and memory model), docs/architecture.md (pipeline and module layout), docs/backend.md (machine-code emission and the two targets), docs/testing.md (observables). Nothing here changes the locked v0.1 docs: every addition below is a proposal that enters the language only through its own design task under the syntax.md §13 rule (one construct at a time, justified against priorities 1–3), and every claim about the compiler is derived from those five documents.

## 1. What the self-hosted compiler needs from its own language

The self-hosted compiler implements the same four-stage pipeline over the same data: the token and node structures of docs/ast.md and the stage contracts of docs/architecture.md §2 and §11, emitting images per docs/backend.md. The inventory below lists the language constructs that implementing this requires, with the v0.1 verdict. "C-port" marks the additions this plan proposes (§3); "adaptation" marks a place where the pomeha compiler does the same job as the C design with an explicit v0.1-compatible mechanism instead of a C-specific one.

| # | Construct the compiler needs | Where the need comes from | v0.1 status | Verdict |
|---|---|---|---|---|
| 1 | Fixed-width integer arithmetic with defined wraparound: offsets, counters, literal magnitudes, arena capacities, image header fields | ast.md §2, §3.2, §10.1; backend.md §6–§7 | 9 primitives, two's-complement wraparound defined (syntax.md §8.5) | covered |
| 2 | Bitwise and shift operators, `%`, comparisons, eager bool logic: hashing, masking, decimal/hex formatting, LE field math, flags | syntax.md §8.2 | complete operator set, no short-circuit | covered |
| 3 | `if`/`while`/`break`/`continue`/`return` and recursion: recursive-descent parser, tree walks, two-pass resolution | syntax.md §6.6, §7 | control flow set + allowed recursion | covered |
| 4 | Explicit casts integer↔pointer and pointer↔pointer: syscall marshalling, byte-level buffers, address arithmetic `(*p)` style | syntax.md §8.7, §9 | one `as` rule covers all four directions | covered |
| 5 | Unaligned multi-byte loads and stores for little-endian PE/ELF header fields through cast pointers | backend.md §6.1, §7.1 | unaligned access through pointers is allowed (syntax.md §8.5) | covered |
| 6 | Composite records with fixed field layout: Span, Slice, Token, Type, Expr, Stmt, Block, Param, Decl, Program (ast.md §2–§7), Arena (ast.md §10.1), fixup records (backend.md §3.2), name-table and section-buffer records | ast.md §1 principles | no struct, no composite type (syntax.md §4.5, §13) | missing — addition A1 |
| 7 | Variant payload storage inside the node records: Token.v, Expr.u, Stmt.u, Decl.u (ast.md unions) | ast.md §3.2, §5, §6, §7 | no union (§13) | missing — addition A2 |
| 8 | Byte size of its own records for arena and buffer sizing (`n * size` arithmetic) | ast.md §10.1 allocation rule | no `sizeof` (§13) | missing — addition A3 |
| 9 | Kernel services for a freestanding binary: read input files, write the output image, write stderr, allocate memory | architecture.md §2 host contact; §3 diagnostics | no construct can emit a `syscall`; no libc, no assembly (README non-goals) | missing — addition A4 |
| 10 | Access to process arguments (`--target`, input paths, `-o`) | architecture.md §2 CLI; backend.md §7.2 stub reads no argc/argv | `fn main() -> i32` takes no parameters; nothing exposes argv | needs decision — §2.5 |
| 11 | Compile-time unbounded const-eval arithmetic (wider than u64 intermediates) | syntax.md §6.3, §8.6 L3: unbounded evaluation, per-`as` narrowing, fit checks | u64 only; 64×64 products and large shifts exceed u64 | needs decision — §7 |
| 12 | Arrays of records and pointer-walked trees (contiguous sibling lists, Program declaration array) | ast.md §5–§7 | fixed `[N]T` storage + `&`/`(*p)[i]` access | covered (after A1) |
| 13 | Static fixed-capacity stage memory with explicit bounds diagnostics (token arena, AST arena, sema facts, per-section code buffers) | ast.md §10.1–§10.2 | fixed-capacity arrays, arena bump, exhaustion = diagnostic; no allocator, no growth needed | covered |
| 14 | Name lookup over one flat namespace (two-pass resolution, no shadowing check) | syntax.md §2; ast.md §11 | hash table on fixed arrays, identifiers are (off,len) slices, byte-compare loops | covered |
| 15 | Diagnostics: exact stderr bytes `<file>:<line>:<col>: error: <message>`, fail-fast, exit 0/1 | architecture.md §3 | u64→decimal formatting loops + stderr write (via A4); messages are byte arrays | covered (with A4) |
| 16 | Image emission: build sections in memory, one fixup patch pass, serialize PE32+/ELF64, write once at the end only on full success | architecture.md §1; backend.md §2; ast.md §10.2 | per-section fixed buffers, cast-pointer stores (row 5), write-at-end | covered (with A4) |
| 17 | Target hooks (entry stub generator, image writer) without function pointers | backend.md §5 descriptor hooks | function pointers excluded (§13); explicit dispatch on the target id at the registry, one place; descriptor stays data-only, codegen never branches on target | covered — adaptation |
| 18 | Multi-file programs for its own ~13 sources | architecture.md §5 file-for-file mirror | one flat namespace, order-independent, no headers (syntax.md §2) | covered |
| 19 | Strings for identifiers and messages | ast.md §2 Slice; syntax.md §3.2 | identifiers are source slices; messages are `[N]u8` byte arrays written by length | covered — no string type needed |

Reading: the only hard gaps are rows 6–9 — struct, union, `size_of`, and one syscall builtin — plus two decisions (rows 10–11). Everything else the pipeline needs is already expressible in v0.1. Growable buffers and `realloc` are deliberately absent: ast.md §10.1 fixes the static fixed-block memory model, so no dynamic-array construct is proposed (row 13).

## 2. The Linux runtime story (freestanding, zero-dependency)

The self-hosted compiler binary is a static ELF64 executable per backend.md §7: no interpreter, no libc, no crt0. Its own entry stub calls `main` and exits through `exit_group` (backend.md §7.2). Everything else a compiler run needs — input, output, diagnostics, memory — must reach the kernel through one mechanism, stated exactly:

**Mechanism: the raw x86_64 `syscall` interface, exposed by the backend as exactly one builtin.** Codegen lowers calls to the builtin into: number into RAX, arguments into RDI, RSI, RDX, R10, R8, R9 (note: the fourth argument is R10, not RCX — the kernel convention), the `syscall` instruction (`0F 05`, one-byte/0F two-byte map, backend.md §3.1), result in RAX. The instruction itself clobbers RCX and R11 (return rip and rflags); both are volatile in both ABIs (backend.md §4), so the register policy needs no change. No stack arguments exist on this path: every syscall used below takes at most six register arguments. Errors follow the Linux convention: a result in [-4095, -1] is `-errno`; the runtime checks it explicitly. UEFI target: the builtin is a compile error there — firmware services are out of scope for self-hosting (the compiler binary runs on the host, not under firmware).

**How it enters the language** (addition A4, §3): one new keyword `builtin` and one declaration in the runtime module, `fn builtin syscall(n: u64, a1: u64, a2: u64, a3: u64, a4: u64, a5: u64, a6: u64) -> u64`. The declaration is the whole interface: explicit in source, fixed signature checked by sema, no predeclared magic names, no linker tricks. The runtime module wraps it into named wrappers (`sys_open`, `sys_read`, `sys_write`, `sys_close`, `sys_mmap`) with the syscall numbers and flag constants as immutable globals; every call site passes pointers as `(expr as u64)` per §8.7. No assembly is involved anywhere: the instruction is one more entry in the table-driven encoder, the same way the entry stub's `exit_group` is emitted today (backend.md §7.2).

### 2.1 File input

`sys_open(path, O_RDONLY = 0, 0)`, then `sys_read` in a loop into a runtime-provided buffer until it returns 0 (end of file), then `sys_close`. Each input file gets its own buffer, counted against the 2^32-1 per-file limit of the Slice type (ast.md §2); exceeding it is a diagnostic. The buffer indexes feed the Span.file field (ast.md §2).

### 2.2 Image output

The image is serialized in memory first (per-section buffers, one fixup patch pass, container writer — backend.md §2), and only then written: `sys_open(path, O_WRONLY|O_CREAT|O_TRUNC = 1|0x40|0x200, mode 0o644)` followed by a `sys_write` loop that continues until every byte is written (partial writes are possible; the loop is explicit) and `sys_close`. Opening happens after full success, which preserves the architecture.md §1 contract that a failed run leaves no output file.

### 2.3 Diagnostics

The diagnostic funnel (architecture.md §3) formats `<file>:<line>:<col>: error: <message>` into a fixed byte buffer (u64→decimal loops for line and col) and writes it to fd 2 with `sys_write`. diag is the only module that touches fd 2; success prints nothing. fd 2 is assumed to be provided by the launching environment (the normal exec setup); if the write fails, the run reports failure through the exit code.

### 2.4 Arena memory without .bss

The language rule stands unchanged: no .bss and no zero-filled data in emitted images (backend.md §2; syntax.md §5) — the self-hosted compiler cannot declare a 32 MiB zero-initialized global array, and must not. **Mechanism: `sys_mmap` with anonymous private pages** — `sys_mmap(addr = 0, len = capacity, prot = PROT_READ|PROT_WRITE = 3, flags = MAP_PRIVATE|MAP_ANONYMOUS = 0x02|0x20 = 0x22, fd = -1 as u64, offset = 0)`. The kernel returns zeroed, demand-paged memory with no file backing: untouched pages are never resident, exactly the behavior the C compiler gets from its static arrays (ast.md §10.1), while the image file stays small (priority 1). Each arena — tokens 32 MiB, AST 64 MiB (ast.md §10.1 values), plus the sema-facts and codegen capacities of their own stages — is an `Arena` record `{base, cap, used}` whose base comes from one mmap at startup; `arena_alloc` keeps the 8-alignment bump rule and reports exhaustion through diag (fail-fast, no growth, no retry). mmap failure is a diagnostic with no location. Alternatives recorded and rejected: file-backed `.data` zeros (image bloats by every arena capacity — priority 1) and `brk` (more calls, no advantage over one anonymous mapping per arena).

### 2.5 Process arguments

The stub reads no argc/argv and `main` takes no parameters (backend.md §7.2), so v0.1 binaries have no arguments. The compiler binary needs `--target`, input paths and `-o` (architecture.md §2). **Proposed default: read `/proc/self/cmdline`** — `sys_open` + `sys_read` until end of file; the bytes are the argument strings separated by NUL bytes; the runtime splits on NUL into an argv array of (off, len) slices. No stub change, no doc revision, fully explicit in the runtime module. Cost: procfs must be mounted (standard on Linux); if it is unavailable, the run reports a diagnostic and exits 1. The alternative — extending the entry stub to store argc/argv into reserved `.data` slots — is an open decision (§7): it makes arguments cheaper and removes the procfs dependency, but it adds implicit startup state and requires a conscious backend.md §7.2 revision.

### 2.6 Process exit and fail-fast

Exit needs nothing new: `main` returns the i32 code, the existing stub invokes `exit_group` with it (backend.md §7.2); exit codes stay 0 and 1 (architecture.md §3). Fail-fast is realized without `exit()` or `longjmp`: every stage returns an explicit failure indicator at its first diagnostic (sticky, no recovery — architecture.md §3), `main` checks it between stages and returns 1. The observable contract is identical: exactly one diagnostic on stderr, exit code 1, no output file.

## 3. Proposed language additions

Four constructs, each proposed as its own design task (syntax.md §13: one construct at a time). Each entry states the concrete compiler need it traces to and the priority argument.

**A1 — `struct`: named composite record, storage semantics.** Need: every record of the pipeline is composite (row 6): ast.md §2–§7 node and value types, Arena (§10.1), fixup records (backend.md §3.2), name-table entries, section descriptors. Without it the port degenerates into parallel arrays and hand-computed byte offsets: structure becomes implicit (priority 3) and the rewrite loses predictability (priority 4). Shape: fields in declaration order at deterministic offsets — each field naturally aligned (1/2/4/8 by its primitive width, 8 for pointers and nested composites), struct alignment = max field alignment, size rounded up to it; no packing options, one layout rule, so A3 can compute it. Composites are storage, not values, exactly like arrays (syntax.md §10): no implicit copies — no assignment, argument passing or return of a whole struct; access is direct on a binding (`x.kind`) and explicit through pointers (`(*p).kind`, no `->`, no implicit deref — §11.3 preserved); initializers are full explicit field lists (no zero-fill, no partial init — §11.2). Cost on priorities 1–2: zero — field access is one base-plus-offset load/store, the same memory image the C compiler's structs already have.

**A2 — `union`: untagged variant member inside a struct.** Need: the variant payloads of Token.v, Expr.u, Stmt.u, Decl.u (ast.md §3.2, §5–§7). Without it each node carries all variant fields: Expr grows from 40 bytes to roughly 136 bytes (about 3.4×), and the 64 MiB AST arena of ast.md §10.1 then holds about 3.4× fewer nodes — a direct priority-1 cost, paid on every run. Shape: size = largest member, alignment = max member alignment, no tag and no checking: the tag discipline (kind/op fields beside the union) stays in the programmer's hands, fully explicit (priority 3: the language adds no hidden discrimination). Cost on priorities 1–2: negative — it keeps nodes at the ast.md sizes.

**A3 — `size_of(T) -> u64`: compile-time constant operator.** Need: arena and buffer sizing — `arena_alloc(a, n * size_of(Expr))`, per-section buffer capacities, stride arithmetic (ast.md §10.1's every-size-multiple-of-8 rule must be checked against real sizes). Without it the port hardcodes one constant per record; every layout change then touches several constants with no way to verify them (priority 4 risk, silent mismatch). Shape: a constant expression evaluated by sema for any type, result u64; no runtime code (priorities 1–2 untouched); explicit by construction.

**A4 — `builtin fn`: one keyword declaring a machine-level builtin, with exactly one instance.** Need: the freestanding runtime story (§2) — nothing in v0.1 can emit a `syscall` instruction, and inline or external assembly is permanently excluded (syntax.md §13; README non-goals). Shape: `fn builtin syscall(n: u64, a1: u64, a2: u64, a3: u64, a4: u64, a5: u64, a6: u64) -> u64`, Linux target only (a diagnostic under `--target uefi`); sema validates the exact signature; codegen lowers the call to the register sequence of §2. Cost on priorities 1–2: one instruction, zero wrapper overhead; priority 3: the declaration is visible in source and the register contract is documented in backend.md.

**Explicitly rejected additions** (each had a plausible case and fails the minimal-core rule): function pointers (replaced by explicit target dispatch, row 17); strings (slices and byte arrays suffice, row 19); `usize`/`isize` (u64 is the address width on the only target, §8.7); modules and namespaces (one flat namespace suffices, row 18); dynamic arrays and `realloc` (static fixed capacities per ast.md §10.1, row 13); `else if`, `for`, compound assignment (no compiler need; nested `if` and explicit assignment suffice); u128 as a primitive (deferred with row 11 — the representation decision comes first); generics, macros, closures (no need anywhere in the pipeline).

## 4. Porting order and bootstrap checks

**Constraint that shapes everything: no FFI.** Linking C and pomeha code into one hybrid binary is permanently excluded (syntax.md §13; README non-goals), so no stage can be verified by substitution into the C compiler. Every check therefore compares observable artifacts: stderr bytes, emitted image bytes, and the docs/testing.md observables (Linux exit code, UEFI `pmemsave` bytes). Two properties make byte comparison sound: images are deterministic (fixed layouts, TimeDateStamp 0 — backend.md §6.1, fixed base 0x400000 — §7.1), and diagnostics are fail-fast with exact `<file>:<line>:<col>: error: <message>` text (architecture.md §3).

**Phase 0 — land the additions in the C compiler first.** The port is written in v0.1 plus A1–A4, so nothing in §4.1–§4.2 can start before the C compiler implements the four additions. Each becomes its own task: spec (syntax.md v0.2 revision, ast.md node additions if touched), C implementation, C unit tests, and new corpus programs exercising the construct. The C compiler stays the reference implementation throughout Phases 0–A.

**Phase A — port module by module, C compiler bootstraps every build.** Order follows data flow: each module's harness consumes the previously ported stage's output exactly as the stage contracts of ast.md §11 chain them; the container writers are fed synthetic sections first and join the full pipeline last. Per module: (i) a pomeha harness compiled by the C compiler runs the ported module on the ported cases of the corresponding C unit test suite (tests/test_lexer.c, test_parser.c, test_sema.c, test_codegen.c, test_elf.c) and checks expectations via exit code and written digest bytes; (ii) a diagnostic corpus per stage — inputs crafted to fail in exactly that stage (fail-fast guarantees the stage attribution) — byte-compares stderr and exit code against the C compiler on the same input.

| Order | Module (src/selfhost/) | Harness input | Bootstrap check |
|---|---|---|---|
| 1 | runtime.pomeha | harness cases: read/write known bytes, mmap, format numbers, argv parse | run the C-compiled binary on the host; compare written files, digests and exit codes (testing.md layer 3 pattern) |
| 2 | lexer.pomeha (with common, diag, source) | ported test_lexer.c cases; lexical-error corpus | harness expectations per case; stderr bytes + exit code identical to C compiler |
| 3 | parser.pomeha (with ast) | ported test_parser.c cases, tokens from the ported lexer; syntax-error corpus | harness expectations incl. AST shape digest (canonical walk over the ast.md kinds); stderr bytes identical to C compiler |
| 4 | sema.pomeha | ported test_sema.c cases, AST from the ported parser; semantic-error corpus | harness expectations; stderr bytes identical to C compiler; accept-path facts validated downstream in step 5 |
| 5 | codegen.pomeha | ported test_codegen.c instruction/fixup/fold/narrow cases on hand-built checked programs + sema facts | emitted byte sequences equal to the C unit-test expectations |
| 6 | target_uefi.pomeha (PE writer + stub) | ported PE header/section/fixup cases (test_codegen.c) + synthetic sections; then full corpus | `.efi` images byte-identical to C compiler output; UEFI integration via testing.md (`pmemsave`) on tests/uefi_main.pomeha |
| 7 | target_linux.pomeha (ELF writer + stub) | ported test_elf.c cases + synthetic sections; then full corpus | ELF images byte-identical to C compiler output; Linux integration exit code 42 on tests/linux_main.pomeha |
| 8 | main.pomeha (CLI, wiring, target registry) | full corpus incl. CLI usage errors, IO-error cases (missing input, unwritable output) | stderr bytes + exit codes identical to C compiler for every corpus input and both targets; outputs byte-identical |

**Corpus and reference artifacts.** tests/selfhost/corpus/ holds the inputs: the syntax.md §15 annotated example (every v0.1 construct), tests/uefi_main.pomeha, tests/linux_main.pomeha, per-construct programs extracted from the C unit tests, the per-stage error corpora, and Phase-0 programs exercising A1–A4. tests/selfhost/reference/ holds the reference stderr texts and reference images, produced once by the C compiler and regenerated only when the corpus changes. The harness suite (tests/selfhost/harness_*.pomeha) is itself compiled by both compilers as corpus input.

**Phase B — the flip.** Gate: every corpus input produces byte-identical images and stderr and equal exit codes from both compilers, for both targets. Then build.sh compiles the sources with the self-hosted compiler: `pomeha_self --target linux <src/selfhost/*.pomeha> -o build/pomeha_self2`. The completion check is the fixed point: `pomeha_self2` must (i) reproduce the reference artifacts on the whole corpus, and (ii) compile its own sources into bytes identical to `pomeha_self` — compiling the compiler with itself reproduces the same binary. After the gate the default build path stops invoking `cc`; the C compiler remains buildable in an explicit legacy mode for reference comparison during a transition window and is removed by a later cleanup task.

## 5. Source layout and build.sh driving

**Layout.** The pomeha compiler adopts the C structure file-for-file (architecture.md §5) under src/selfhost/. The flat namespace replaces the .h/.c split entirely: no headers, every declaration visible in two passes (syntax.md §2). The one file with no C counterpart is the runtime module — the C compiler gets its host contact from the four C files of architecture.md §2, the pomeha compiler concentrates the same contact in one explicit module (§2 above).

```
src/selfhost/
  common.pomeha        constants: stage ids, exit codes, target names, arena capacities (common.h)
  diag.pomeha          the one funnel: format + stderr write (diag.h/diag.c)
  runtime.pomeha       syscalls, mmap arenas, file read/write, argv parse (new; the host contact)
  source.pomeha        whole-file input loading (source.c)
  lexer.pomeha         stage 1 (lexer.c/lexer.h; token layout per ast.md §3)
  ast.pomeha           node records + arena (parser.h AST types / ast.md §4–§10)
  parser.pomeha        stage 2 (parser.c)
  sema.pomeha          stage 3 (sema.c)
  codegen.pomeha       stage 4 (codegen.c)
  target.pomeha        registry: descriptors + explicit writer dispatch (target.c)
  target_uefi.pomeha   PE32+ writer + entry stub (target_uefi.c/pe.c)
  target_linux.pomeha  ELF64 writer + entry stub (target_linux.c/elf.c)
  main.pomeha          CLI, stage wiring, exit code (main.c)
tests/selfhost/
  harness_*.pomeha     per-module harnesses (§4)
  corpus/*.pomeha      inputs (§4)
  reference/           reference stderr + images from the C compiler (§4)
```

**build.sh until self-hosting completes** (POSIX sh only, no new tools; any failed check exits nonzero — the existing test-mode rule). One mode drives three phases, so the script never changes shape while the work proceeds:

- Phase 0: unchanged C build plus C unit tests; the new addition tasks add their corpus programs. The script notices nothing yet.
- Phase A: after the C build, the script adds (1) `build/pomeha --target linux <all src/selfhost/*.pomeha> -o build/pomeha_self`; (2) build and run every harness; (3) for every corpus input and both targets: run `build/pomeha` and `build/pomeha_self`, byte-compare images and stderr, compare exit codes. Any mismatch fails the build.
- Phase B: the same checks, but the builder is now `build/pomeha_self` (§4 gate and fixed point). Once green, the default `./build.sh` path is: `build/pomeha_boot` (the previous self-hosted binary, kept from the last green run) compiles src/selfhost → `build/pomeha`; the harnesses, corpus and fixed-point checks run on it. `cc` is off the critical path; the C build survives only in the explicit legacy mode.

## 6. Settled decisions

1. The additions are exactly four — struct, union, size_of, builtin fn (A1–A4) — each its own design task under the syntax.md §13 process, landed in the C compiler before porting starts.
2. The kernel interface is one builtin lowering to the raw `syscall` instruction (§2), Linux target only; no assembly, no other builtins.
3. Arena memory is mmap MAP_ANONYMOUS (§2.4): no .bss, no zero-fill, no file-backed zeros; the language's no-.bss rule is untouched.
4. Process exit stays with the existing stub and exit_group (backend.md §7.2); fail-fast is explicit error returns with the same observable contract (§2.6).
5. Porting order and checks follow §4: data-flow order, no-FFI artifact comparison, reference corpus from the C compiler, byte equality of images and stderr as the parity standard, fixed point as the completion gate.
6. Function pointers stay excluded; target dispatch is explicit at the registry (row 17). Modules, strings, usize, dynamic arrays stay excluded (§3 rejections).
7. The self-hosted compiler targets Linux for its own binary and keeps emitting both targets (UEFI output is data written by syscalls, not executed on the host).

## 7. Open decisions

1. **Unbounded const-eval representation** (row 11): the C implementation's width for "unbounded" arithmetic is not recorded in the provided docs. Candidates: a wider primitive (u128) versus hand-written wide multiply/divide helpers in pomeha. Decide by consulting src/sema.c when the port reaches sema; until then the port target is "bit-identical const-eval results with the C compiler", and the corpus pins the boundary cases (u64-magnitude products, large shift counts, negative shift counts).
2. **argv mechanism** (row 10): default is /proc/self/cmdline (§2.5); the stub-extension alternative needs a backend.md §7.2 revision. Decide before porting main.pomeha (step 8); either way the rest of the plan is unaffected because runtime.pomeha hides the choice behind one function.
3. **Exact syntax of A1–A4** (declaration forms, cast placement in builtin calls, whether size_of is written `size_of(T)` or as a keyword operator): decided by the four design tasks of Phase 0; this doc fixes only their semantics and justification.
4. **Sema-facts and codegen buffer capacities** for the self-hosted binary: ast.md §10.1 fixes only the token and AST arenas; the other stages' capacities follow their own design tasks, starting from the C values.

## 8. Decisions for review

Consolidation of every open decision this draft states, prepared for user review (T18). D1–D4 put the four proposed language additions of §3 to an accept/reject vote; D5–D8 collect every other open point: the unbounded const-eval representation (§7 item 1; row 11), the argv mechanism (§7 item 2; §2.5; row 10), the exact syntax of A1–A4 (§7 item 3) and the sema-facts/codegen buffer capacities (§7 item 4). Nothing here is applied: the settled content above is unchanged, docs/syntax.md stays locked v0.1, and accepting an addition only starts its own Phase 0 design task (§4), which alone may revise syntax.md under the §13 process, one construct at a time. Each item states the options, the impact on priority 1 (minimal memory), priority 2 (speed) and the porting stages of §4, and one recommendation. Answer each item in chat by its D-id (for example: `D1 accept`, `D2 reject`, `D5 u128`, `D6 cmdline`, `D7 defer`, `D8 defer`).

**D1 — Addition A1 `struct` (§3; row 6): accept or reject.** Named composite records with fixed field layout, the storage form for every pipeline record: ast.md node and value types, Arena, fixup records, name-table entries, section descriptors.
- Options: (a) accept as specified — fields in declaration order at natural alignment, struct alignment = max field alignment, composites are storage not values, no implicit copies, access as `x.kind` and `(*p).kind`; (b) reject — the port degenerates into parallel arrays and hand-computed byte offsets (§3).
- Priority 1 (minimal memory): zero — field access is one base-plus-offset load/store, the same memory image the C compiler's structs already have (§3).
- Priority 2 (speed): zero — the same addressing, no indirection (§3).
- Porting stages (§4): all modules — runtime (Arena), lexer (Token), ast/parser/sema/codegen (node and name-table records), both container writers (fixup and section records); row 12 is covered only after A1; without it Phase 0 cannot land, so no porting step can start.
- Recommendation: accept — the precondition of the whole porting plan at no cost to priorities 1–2.
- Outcome: accept — precondition of the port: the ast.md records are composites; without it Phase 0 cannot land.

**D2 — Addition A2 `union` (§3; row 7): accept or reject.** Untagged variant member inside a struct for Token.v, Expr.u, Stmt.u, Decl.u; the tag discipline stays with the kind/op fields beside it (no tag, no checking).
- Options: (a) accept as specified — size = largest member, alignment = max member alignment; (b) reject — each node carries all variant fields: Expr grows from 40 to roughly 136 bytes (about 3.4×) and the 64 MiB AST arena holds about 3.4× fewer nodes (§3).
- Priority 1 (minimal memory): accepting keeps nodes at the ast.md sizes ("cost on priorities 1–2: negative", §3); rejecting is a direct priority-1 cost paid on every run (§3).
- Priority 2 (speed): the union is plain storage with no checking — no runtime cost (§3); rejecting makes nodes carry all variant fields (Expr about 3.4× larger, §3).
- Porting stages (§4): lexer (Token.v, step 2) and the node records of parser, sema and codegen (steps 3–5), plus the 64 MiB AST arena sizing.
- Recommendation: accept — it is what keeps the ported compiler at the ast.md memory model (§1 row 7).
- Outcome: accept — keeps nodes at the locked ast.md layouts; rejection costs about 3.4× node memory, a direct priority-1 cost.

**D3 — Addition A3 `size_of(T) -> u64` (§3; row 8): accept or reject.** Compile-time constant operator for record sizes: arena and buffer sizing, `arena_alloc(a, n * size_of(Expr))`, per-section buffer capacities, stride arithmetic against the ast.md §10.1 multiple-of-8 rule.
- Options: (a) accept as specified — a constant expression evaluated by sema for any type, result u64, no runtime code; (b) reject — the port hardcodes one constant per record and every layout change touches several constants with no way to verify them (§3: silent mismatch risk).
- Priority 1 (minimal memory): no runtime code and no storage — priorities 1–2 untouched (§3).
- Priority 2 (speed): no runtime code (§3) — it replaces hand-maintained constants with verified ones at compile time only.
- Porting stages (§4): runtime (arena sizing, §2.4), ast (arena_alloc stride checks), codegen (per-section buffer capacities); setup code of all ported stages.
- Recommendation: accept — it removes the silent-constant-mismatch risk of the port at zero runtime cost (§3).
- Outcome: accept — compile-time verification of the ast.md §10.1 layout rules that C gets from static asserts; zero runtime cost.

**D4 — Addition A4 `builtin fn` (§3; row 9): accept or reject.** One keyword with exactly one instance — `fn builtin syscall(n: u64, a1: u64, a2: u64, a3: u64, a4: u64, a5: u64, a6: u64) -> u64` — lowered to the raw `syscall` instruction (§2); Linux target only, a diagnostic under `--target uefi`.
- Options: (a) accept as specified — sema validates the exact signature, codegen emits the §2 register sequence (number in RAX, args in RDI, RSI, RDX, R10, R8, R9, result in RAX); (b) reject — nothing in v0.1 can emit a `syscall` instruction and assembly is permanently excluded (§13), so the freestanding runtime story of §2 has no mechanism and the porting plan cannot proceed.
- Priority 1 (minimal memory): one instruction, zero wrapper overhead, no added data in the image (§2–§3).
- Priority 2 (speed): one instruction per kernel call, zero wrapper overhead (§3).
- Porting stages (§4): runtime.pomeha is step 1 and the host contact (§5): file input (§2.1), image output (§2.2), diagnostics (§2.3), mmap arenas (§2.4) and argv (§2.5) all lower through it; codegen gains one encoder entry (§2); every later step consumes it.
- Recommendation: accept — the only stated kernel-contact mechanism left open by the no-assembly and no-FFI exclusions (§2, §3, §13).
- Outcome: accept — the only kernel-contact mechanism left open under the no-assembly and no-FFI exclusions; without it §2 has no mechanism.

**D5 — Unbounded const-eval representation (§7 item 1; row 11): u128 primitive or wide helpers.** The C implementation's width for "unbounded" const-eval arithmetic is not recorded in the provided docs; the ported sema must reproduce its results.
- Options: (a) a wider primitive (u128) — deferred with row 11 and excluded until this decision (§3); (b) hand-written wide multiply/divide helpers in pomeha (§7 item 1).
- Priority 1 (minimal memory): (a) adds a 16-byte primitive to the language; (b) keeps u64-only storage at the cost of helper code.
- Priority 2 (speed): const-eval is compile-time work (syntax.md §6.3, §8.6 L3) — user-program speed is unaffected either way; the draft records no compiler-speed difference between the candidates.
- Porting stages (§4): the sema port (step 4); timing per §7 item 1 — decide by consulting src/sema.c when the port reaches sema; the Phase 0 corpus pins the boundary cases (u64-magnitude products, large shift counts, negative shift counts); nothing before step 4 depends on the choice.
- Recommendation: keep it deferred per §7 item 1 — decide at the sema port after reading src/sema.c, with bit-identical const-eval results against the C compiler as the gate; u128 stays excluded until then (§3).
- Outcome: deferred to the sema port (§4 step 4) — decide after reading src/sema.c; u128 stays excluded until then; the gate is bit-identical const-eval against the C compiler.

**D6 — argv mechanism (§7 item 2; §2.5; row 10): /proc/self/cmdline or stub argc/argv.** How the compiler binary gets `--target`, input paths and `-o` while `main` takes no parameters and the stub reads no argc/argv (backend.md §7.2).
- Options: (a) read `/proc/self/cmdline` (proposed default, §2.5) — sys_open + sys_read until end of file, split on NUL into (off, len) slices; no stub change, no doc revision, explicit in the runtime module; procfs must be mounted, else diagnostic and exit 1; (b) extend the entry stub to store argc/argv into reserved `.data` slots — cheaper arguments and no procfs dependency, but implicit startup state and a conscious backend.md §7.2 revision (§2.5, §7 item 2).
- Priority 1 (minimal memory): (a) leaves the emitted image untouched; (b) reserves startup slots in every binary's image and adds implicit startup state (§2.5).
- Priority 2 (speed): (b) makes arguments cheaper (§2.5); (a) pays one procfs read and NUL split at startup.
- Porting stages (§4): runtime.pomeha (argv parse) and main.pomeha (step 8); decide before porting main.pomeha (§7 item 2); either way the rest of the plan is unaffected — runtime.pomeha hides the choice behind one function (§7 item 2).
- Recommendation: (a) /proc/self/cmdline — the draft's proposed default (§2.5); revisit (b) only if procfs-unavailable environments matter.
- Outcome: option (a) — /proc/self/cmdline.

**D7 — Exact syntax of A1–A4 (§7 item 3): defer to the Phase 0 design tasks or pre-decide now.** The declaration forms, the cast placement in builtin calls, and whether size_of is written `size_of(T)` or as a keyword operator; this doc fixes only their semantics and justification (§3).
- Options: (a) defer all exact syntax to the four Phase 0 design tasks, as §7 item 3 states; (b) pre-decide forms in this review — the draft names one concrete fork: `size_of(T)` call form versus keyword-operator form.
- Priority 1 (minimal memory): none — spelling only; the semantics and layout rules are fixed by D1–D4.
- Priority 2 (speed): none — the lowering does not depend on the spelling.
- Porting stages (§4): the Phase 0 spec tasks (each addition's syntax.md v0.2 revision, ast.md node additions if touched), the C implementations, and the ported lexer/parser/sema/codegen that must parse the chosen forms.
- Recommendation: defer to the Phase 0 design tasks (§7 item 3) — the plan needs the semantics, which §3 already fixes; the spelling can follow each design task.
- Outcome: option (a) — exact A1–A4 syntax deferred to each Phase 0 design task.

**D8 — Sema-facts and codegen buffer capacities (§7 item 4): confirm the drafted path or fix values now.** ast.md §10.1 fixes only the token (32 MiB) and AST (64 MiB) arenas; the other stages' capacities for the self-hosted binary are not yet fixed.
- Options: (a) confirm the drafted path — each stage's own design task fixes its capacity, starting from the C values (§7 item 4); (b) fix specific capacities in this review.
- Priority 1 (minimal memory): the capacities bound the compiler's own memory; mmap arenas are demand-paged, so oversized capacities cost address space, not resident memory, and undersized ones hit the exhaustion diagnostic (§2.4).
- Priority 2 (speed): none recorded — exhaustion is a fail-fast correctness concern (§2.4), not a performance one.
- Porting stages (§4): common.pomeha holds the capacity constants (§5); runtime.pomeha (arena setup), sema (facts arena) and codegen (per-section buffers) consume them.
- Recommendation: (a) as drafted — start from the C values and refine in each stage's design task (§7 item 4).
- Outcome: option (a) — capacities start from the C values and are fixed by each stage's design task.
