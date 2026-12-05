Status: locked v0.1 (2026-12-05)

# Testing

Decided test approach for the pomeha compiler (task T4). All testing runs on plain `cc` and `sh`; no test frameworks, no third-party build tools anywhere in the build or test chain. Targets, stated identically in the design docs: first target UEFI x86_64 (PE32+), second Linux x86_64 (ELF64); QEMU+OVMF are test-only.

## Layers

1. **Unit tests (host).** One small C test executable per compiler module. `tests/unit/<module>_test.c` has its own `main()` with explicit assertions and is compiled together with the module sources from `src/`. A failing check prints its name and exits nonzero; exit 0 means the module passed.
2. **Integration tests, UEFI target.** A sample `.pomeha` program is compiled to the UEFI target and the produced image is booted in QEMU with OVMF firmware. pomeha v0.1 has no output facilities (docs/syntax.md §13), so a sample that must expose a computed value stores it at a fixed guest address recorded next to the sample; the test reads that memory back with the QEMU monitor (`pmemsave`) and compares it with the expected bytes. The serial log is captured for diagnosis only.
3. **Integration tests, Linux target (native).** A sample `.pomeha` program is compiled to the Linux target and the produced executable is run directly on the host; its exit code is checked against the expected value. A v0.1 program produces no other output (the backend stub's only syscall is exit_group, docs/backend.md §7.2); a faulty sample terminates by signal, which the test also detects.

QEMU and OVMF are test-only infrastructure. They never enter the compiler, the runtime, the language output, or any shipped artifact; everything shipped keeps the zero-dependency rule. Only layer 2 needs QEMU/OVMF installed on the test machine.

## Directory layout

```
tests/
  unit/                one <module>_test.c per compiler module
  integration/uefi/    sample .pomeha programs for the UEFI target
  integration/linux/   sample .pomeha programs for the Linux target
build/tests/           test binaries and run artifacts (generated)
```

## How to add a test

- Unit: add `tests/unit/<module>_test.c` with a `main()` that runs the checks for one module (replace `<module>` with the real module name) and compile it together with that module's sources.
- Integration: add a sample `.pomeha` program under `tests/integration/uefi/` or `tests/integration/linux/` and record the expected result next to it.

## How to run tests

Build the compiler first with `./build.sh`.

- Unit, example for a module named `lexer` (names follow the real modules once they exist):

```
cc -std=c11 -O2 -Wall -Wextra -o build/tests/lexer_test tests/unit/lexer_test.c src/lexer.c
./build/tests/lexer_test
```

- Integration, UEFI: compile a sample to the UEFI target, copy the image into a FAT drive as `EFI/BOOT/BOOTX64.EFI`, then boot and capture the serial log:

```
qemu-system-x86_64 -bios OVMF.fd \
  -drive format=raw,file=fat:rw:build/tests/uefi \
  -serial file:build/tests/uefi_serial.log
```

Read back the sample's fixed result address with the QEMU monitor (`pmemsave`) and compare the bytes with the expected value recorded next to the sample; `build/tests/uefi_serial.log` is kept for diagnosis.

- Integration, Linux: compile a sample to the Linux target and run the produced executable on the host; compare output and exit code with the expected result.
