# pomeha

![pomeha](logo.png)

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

A minimal, fully explicit systems programming language for x86_64 bare metal — designed to build a 64-bit OS from scratch, booting via UEFI.

**Status: implemented.** Syntax v0.1 locked (2026-12-05). A dependency-free C11 compiler in `src/` implements it end to end — lexer, parser, sema, a table-driven x86_64 machine-code emitter, a PE32+ writer for UEFI and an ELF64 SysV writer for Linux, with no libc, no assembler, no linker; entry point `fn main() -> i32` on both targets. Next milestone: self-hosting ([docs/selfhosting.md](docs/selfhosting.md)).

## Priorities

1. Minimal memory consumption
2. Speed
3. Explicitness — no hidden or implicit behavior
4. AI-assisted development — simple, predictable, token-efficient
5. Minimal core — nothing enters the language unless its absence hurts performance

## Language at a glance (v0.4)

- 14 keywords, 9 primitive types: `bool`, `i8 i16 i32 i64`, `u8 u16 u32 u64`
- Raw pointers `*T`, fixed-size arrays `[N]T`, `struct` records, untagged `union`s and the compile-time `size_of(T)`; composites are storage (no whole-composite copy, pass, or return); no floats, strings, enums or generics
- Everything explicit: mandatory type annotations and initializers, explicit `as` casts, explicit `*` and `&`, `bool` conditions, explicit `return`
- No implicit conversions, no truthiness, no short-circuit (`&` `|` `^` on bool are eager; `==` `!=` on bool compare raw bytes), no shadowing, no overloading, no inference for typed values
- Control flow only via `if` / `while` / `break` / `continue` / `return`; braces always mandatory
- Defined semantics: two's-complement wraparound, shift counts modulo width, unchecked indexing; every platform-dependent edge rule is documented
- Flat order-independent namespace, compile-time-initialized globals (no .bss, no zero-fill), entry point `fn main() -> i32` on both targets
- ASCII sources, `.pomeha` extension, `//` comments

```pomeha
fn bit_count(x: u32) -> u32 {
    let mut n: u32 = 0;
    let mut v: u32 = x;
    while v != 0 {
        n = n + (v & 1);
        v = v >> 1;
    }
    return n;
}

fn main() -> i32 {
    if bit_count(0xF0F0) == 8 {
        return 0;
    } else {
        return 1;
    }
}
```

## Compiler design

Four stages, one pass each: **lexer → parser → semantic → codegen**. A stage runs only if the previous one produced zero diagnostics.

Codegen emits x86_64 machine code directly — the compiler is also the linker. No assembler, no object files, no external linker, no libc, no third-party dependencies anywhere in the compiler or its output.

Two targets share one codegen — UEFI first, Linux second; a target is an ABI descriptor plus a container writer:

| target | image | ABI |
| --- | --- | --- |
| `uefi` | PE32+ `.efi` application | Microsoft x64 |
| `linux` | static ELF64 executable, no interpreter | System V AMD64 |

Diagnostics: one message on stderr, `<file>:<line>:<col>: error: <message>`, fail-fast. Exit 0 on success (silent), 1 on any failure.

The compiler is written in C11 now and is meant to be self-hosted in pomeha later.

## Build

Plain POSIX `sh` and `cc` only — no make, no third-party build tools.

```sh
./build.sh        # -> build/pomeha (src/*.c, cc -std=c11 -O2)
./build.sh test   # -> build and run tests/test_*.c (src/*.c except src/main.c)
```

CLI (every argument required, no defaults):

```sh
./build/pomeha --target uefi  hello.pomeha -o hello.efi
./build/pomeha --target linux hello.pomeha -o hello
```

## Testing

- Unit: one small C test executable per compiler module, explicit assertions, no frameworks — `tests/test_<module>.c` for lexer, parser, parser_union, sema, codegen, elf and pe; `./build.sh test` compiles and runs them.
- Corpus: `tools/corpus_check.sh` compiles every runnable program in `tests/selfhost/corpus/a[2-9]_*.pomeha` (unions, `size_of`, calls with stack arguments, wide constants, composite alignment), runs it on Linux and requires exit code 0; the same sources are compiled for UEFI.
- All together: `sh tools/check.sh`.
- Integration (UEFI): `tools/uefi_check.sh` compiles a sample, boots the image in QEMU with OVMF and reads the sample's fixed result address back with the QEMU monitor (`pmemsave`); the serial log is for diagnosis only.
- Integration (Linux): `tools/linux_check.sh` compiles a sample, runs the produced ELF64 natively and requires the expected exit code (42); the language has no output facilities.

QEMU and OVMF are test-only infrastructure and never enter any shipped artifact. Details: [docs/testing.md](docs/testing.md).

## Repository layout

```
docs/         syntax.md, architecture.md, backend.md, testing.md, selfhosting.md
src/          compiler sources (C11): main.c, lexer.c/.h, parser.c/.h, sema.c/.h, codegen.c/.h, pe.c, elf.c
tests/        test_<module>.c unit tests (lexer, parser, parser_union, sema, codegen, elf, pe); samples uefi_main.pomeha, linux_main.pomeha; selfhost/corpus/ runnable programs
tools/        check.sh, uefi_check.sh, linux_check.sh, corpus_check.sh
ai/           the whole AI workflow system in one folder: ai.py, prompts, USAGE.md, plus project context (PROJECT.md, INDEX.md, BACKLOG.md, LOG.md, TASKS.md, summaries, history)
build.sh      build script
```

## AI-assisted workflow

Development runs as a file-driven loop: `python ai/ai.py next` packs the relevant context into `ai/_packs/`, the AI returns a git patch, you apply it with `git apply --recount <path>`, run tests, commit, then `python ai/ai.py done`. See [ai/USAGE.md](ai/USAGE.md).

## Documentation

- [docs/syntax.md](docs/syntax.md) — normative v0.1 syntax, type rules, EBNF grammar, annotated example
- [docs/architecture.md](docs/architecture.md) — pipeline, module layout, diagnostics, target abstraction
- [docs/backend.md](docs/backend.md) — instruction encoding, register policy, PE32+ and ELF64 emission
- [docs/testing.md](docs/testing.md) — test layers and how to run them
- [docs/selfhosting.md](docs/selfhosting.md) — self-hosting design, porting plan and decisions for review

## Non-goals

FFI and C interop, inline or external assembly, bindings to other languages, third-party dependencies, implicit conversions, dynamic linking, debug info, exception unwinding.

## License

MIT — see [LICENSE](LICENSE).