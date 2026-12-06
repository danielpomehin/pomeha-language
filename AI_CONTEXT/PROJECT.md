# PROJECT: pomeha (pomeha-language)

## Goals and priorities
- Compiled systems programming language "pomeha"; source files use `.pomeha`.
- End goal: user builds a 64-bit OS from scratch, booting via UEFI on x86_64 bare metal.
- Priorities in order:
  1. Minimal memory consumption.
  2. Speed / performance.
  3. Explicitness: no hidden or implicit behavior.
  4. Optimized for AI-assisted development: simple, predictable, token-efficient.
  5. Minimal core: nothing enters the language unless its absence hurts performance.
- Audience: the user only; no other users to target.

## Stack
- Compiler first written in C (dependency-free), later self-hosted: rewritten in pomeha.
- Zero third-party dependencies anywhere: compiler, runtime and language output use no C libraries, no assembler, no bindings to other languages.

## Run/Test/Build
- Build on host: build.sh (POSIX sh) compiles all src/*.c with cc -std=c11 -O2 into build/pomeha; no make, no third-party tools.
- Tests: host C unit tests per compiler module; UEFI integration in QEMU+OVMF; native Linux target for integration runs; QEMU+OVMF are test-only infrastructure (docs/testing.md).

## Conventions
- Naming: language "pomeha", repo "pomeha-language", sources "*.pomeha".
- Project context and docs in English for token efficiency; chat with user in Russian.
- Everything explicit; verbose clarity preferred over clever brevity.

## Do not
- No FFI, no C library support, no inline or external assembly, no bindings to other languages.
- No third-party dependencies (0 deps).
- No implicit conversions, implicit initialization or other hidden behavior.
- Do not grow the language without need; check every feature against priorities 1-2.

## Key decisions
- Compiler must produce freestanding x86_64 code with no other-language tooling involved.
- Settled: test infrastructure is QEMU+OVMF (test-only); Linux x86_64 is the second compiler target, UEFI x86_64 bare metal is the first; language syntax v0.1 chosen by AI per project goals, spec in docs/syntax.md.
- Backend approach confirmed at the T5 doc lock review: docs/backend.md locked — direct x86_64 machine-code emission, one fixup pass, PE32+ MS x64 writer for UEFI (first target) and ELF64 SysV writer for Linux (second target); no .bss; entry is `fn main() -> i32` on both targets.
- Explicitness wins over convenience, except where it hurts performance or memory.
- Self-hosting is the long-term path; the C compiler is temporary.
- Minimal-core composition: open, settled incrementally feature by feature against priorities 1-2.
