#!/bin/sh
# linux_check.sh — T16: verify the Linux target end to end, exactly the
# verification documented in docs/testing.md (layer 3):
#   1. build the compiler (./build.sh) and compile the sample to an ELF64
#      executable with --target linux,
#   2. run the produced executable natively on the host (no QEMU/OVMF),
#   3. compare the exit code with the expected value recorded next to the
#      sample (tests/linux_main.pomeha header comment),
#   4. exit nonzero on any mismatch (build, compiler or exit code).
# v0.1 has no output facilities, so the fn main() -> i32 exit code is the
# only observable (docs/testing.md, layer 3); a faulty sample terminates
# by signal, which fails here as a wrong exit code.

set -u

# All paths below are docs/testing.md paths relative to the repo root.
cd "$(dirname "$0")/.." || exit 1

SAMPLE=tests/linux_main.pomeha
EXE=build/tests/linux_main
EXPECTED=42                     # exit code recorded in the sample header comment

fail() {
    echo "linux_check: FAIL: $1" >&2
    exit 1
}

# Inputs: the sample must exist; cc is the build toolchain (build.sh).
[ -f "$SAMPLE" ] || fail "missing $SAMPLE"
command -v cc >/dev/null 2>&1 || fail "cc not found"

# Build the compiler, then the sample; both must succeed.
./build.sh || fail "build.sh failed"
mkdir -p build/tests || fail "cannot create build/tests"
rm -f "$EXE"
./build/pomeha --target linux "$SAMPLE" -o "$EXE" ||
    fail "compiler failed on $SAMPLE"
chmod +x "$EXE" || fail "cannot make $EXE executable"

# Run natively and require the expected exit code; a signal death or a
# failed exec reports a status that fails the comparison too.
"$EXE"
status=$?
[ "$status" -eq "$EXPECTED" ] || fail "exit code $status, expected $EXPECTED"
echo "linux_check: PASS"
