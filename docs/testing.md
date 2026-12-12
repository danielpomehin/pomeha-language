Status: locked v0.1 (2026-12-05); layout and commands brought in line with the repository (2026-12-08)

# Testing

Decided test approach for the pomeha compiler (task T4). All testing runs on plain `cc` and `sh`; no test frameworks, no third-party build tools anywhere in the build or test chain. Targets, stated identically in the design docs: first target UEFI x86_64 (PE32+), second Linux x86_64 (ELF64); QEMU+OVMF are test-only.

## Layers

1. **Unit tests (host).** One small C test executable per compiler module, `tests/test_<module>.c` (own `main()`, explicit assertions, no framework), compiled together with the module sources from `src/`. A failing check prints its name and exits nonzero; exit 0 means the module passed. `sh build.sh test` builds and runs all of them.
2. **Integration tests, UEFI target.** `tests/uefi_main.pomeha` is compiled to the UEFI target and the produced image is booted in QEMU with OVMF firmware (`sh tools/uefi_check.sh`). pomeha has no output facilities (docs/syntax.md §13), so the sample stores its computed value at a fixed guest address; the check reads that memory back with the QEMU monitor (`pmemsave`) and compares it with the expected bytes. The serial log is captured for diagnosis only.
3. **Integration tests, Linux target (native).** `tests/linux_main.pomeha` is compiled to the Linux target and run directly on the host; its exit code is checked (`sh tools/linux_check.sh`). A faulty sample terminates by signal, which the check also detects.
4. **Corpus (host).** `tests/selfhost/corpus/a[2-9]_*.pomeha` are runnable programs, each returning 0 from `main` when all its internal checks pass; `sh tools/corpus_check.sh` compiles every one for Linux, runs it and checks the exit code 0, and compiles it for UEFI. `a1_*` are the compile-error samples for structs (diagnostics are checked by the unit tests).

`sh tools/check.sh` runs the whole chain in order (unit tests, Linux check, corpus, UEFI check) and stops at the first failure. If QEMU or OVMF is missing, the last step exits 77 (skipped, not verified) and so does `check.sh`; ai.py reports that as NOT VERIFIED.

QEMU and OVMF are test-only infrastructure. They never enter the compiler, the runtime, the language output, or any shipped artifact; everything shipped keeps the zero-dependency rule. Only layer 2 needs QEMU/OVMF installed on the test machine.

## Directory layout

```
tests/
  test_lexer.c  test_parser.c  test_parser_union.c  test_sema.c
  test_codegen.c  test_elf.c  test_pe.c      unit tests, one per module
  linux_main.pomeha                          layer 3 sample
  uefi_main.pomeha                           layer 2 sample
  selfhost/corpus/                           layer 4 programs (a1_* errors, a2_*..a9_* runnable)
tools/
  check.sh  linux_check.sh  uefi_check.sh  corpus_check.sh
build/                                       compiler and test binaries (generated, git-ignored)
```

## How to add a test

- Unit: add checks to the `tests/test_<module>.c` of the module, or a new `tests/test_<module>.c` with its own `main()`; `build.sh` compiles every `tests/test_*.c` together with all of `src/*.c` except `main.c`.
- Corpus: add `tests/selfhost/corpus/aN_<name>.pomeha` (N = 2..9) whose `main` returns the number of the first failed check and 0 on success; the header comment states what it covers and `// expected exit: 0`.
- Integration: extend `tests/linux_main.pomeha` or `tests/uefi_main.pomeha` and keep the expected result in the matching tool script.

## How to run tests

```
sh build.sh            # build the compiler into build/pomeha
sh build.sh test       # build and run all unit tests
sh tools/linux_check.sh
sh tools/corpus_check.sh
sh tools/uefi_check.sh # needs qemu-system-x86_64 and OVMF; exits 77 (SKIPPED) if they are missing, UEFI_REQUIRED=1 makes that a failure
sh tools/check.sh      # all of the above in order
```

## Suite layout

A suite is `tests/test_<name>.c` or a directory `tests/test_<name>/` whose `*.c` files
are linked into one binary. `./build.sh test test_<name>` runs one suite.
