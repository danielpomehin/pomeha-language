# Testing

Decided test approach for the pomeha compiler (task T4). All testing runs on plain `cc` and `sh`; no test frameworks, no third-party build tools anywhere in the build or test chain.

## Layers

1. **Unit tests (host).** One small C test executable per compiler module. `tests/unit/<module>_test.c` has its own `main()` with explicit assertions and is compiled together with the module sources from `src/`. A failing check prints its name and exits nonzero; exit 0 means the module passed.
2. **Integration tests, UEFI target.** A sample `.pomeha` program is compiled to the UEFI target and the produced image is booted in QEMU with OVMF firmware. The result is checked against the expected guest serial/console output.
3. **Integration tests, Linux target (native).** A sample `.pomeha` program is compiled to the Linux target and the produced executable is run directly on the host; its output and exit code are checked.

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

- Integration, UEFI: compile a sample to the UEFI target, then boot the image and capture serial output:

```
qemu-system-x86_64 -bios OVMF.fd -serial file:build/tests/uefi_serial.log
```

Compare `build/tests/uefi_serial.log` with the expected result.

- Integration, Linux: compile a sample to the Linux target and run the produced executable on the host; compare output and exit code with the expected result.
