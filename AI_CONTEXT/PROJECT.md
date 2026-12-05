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

## Status
- Empty project, design phase. No compiler, runtime, stdlib or `.pomeha` sources exist yet.
- Only AI_CONTEXT scaffolding exists (README.md, INDEX.md, PROJECT.md, summaries/).

## Stack
- Compiler first written in C (dependency-free), later self-hosted: rewritten in pomeha.
- Zero third-party dependencies anywhere: compiler, runtime and language output use no C libraries, no assembler, no bindings to other languages.

## Run/Test/Build
- Not decided yet.
- Assumed baseline: a plain C toolchain on the host builds the compiler as a normal executable; test approach TBD.

## Structure notes
- AI_CONTEXT/ holds project context for AI sessions: README.md (rules), INDEX.md (generated), PROJECT.md (this file), summaries/ (per-file summaries).
- No source tree yet; create it when first compiler modules appear.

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
- Compiler must produce freestanding x86_64 code with no other-language tooling involved; backend strategy is open.
- Explicitness wins over convenience, except where it hurts performance or memory.
- Self-hosting is the long-term path; the C compiler is temporary.
- Syntax, minimal-core composition, testing approach: open questions to settle incrementally.
