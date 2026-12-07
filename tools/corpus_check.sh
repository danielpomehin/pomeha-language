#!/bin/sh
# corpus_check.sh — T37 + T44: verify the union corpus (a2_*.pomeha) and
# the size_of corpus (a3_*.pomeha), the layer-3 integration check of
# docs/testing.md applied to the corpus directory, mirroring
# tools/linux_check.sh:
#   1. build the compiler (./build.sh),
#   2. compile every tests/selfhost/corpus/a2_*.pomeha and a3_*.pomeha
#      with --target uefi (image is produced, not run: QEMU+OVMF are
#      test-only and not needed here) and with --target linux,
#   3. run each Linux executable natively on the host and compare
#      the exit code with the expected value recorded in the
#      sample ("// expected exit: N" in its header comment),
#   4. exit nonzero on any mismatch (build, compile or exit code).
# The samples self-check: exit code 0 means every check passed;
# a nonzero code is the number of the first failed check.

set -u

# All paths below are docs/testing.md paths relative to the repo root.
cd "$(dirname "$0")/.." || exit 1

CORPUS=tests/selfhost/corpus
OUT=build/tests/corpus

fail() {
    echo "corpus_check: FAIL: $1" >&2
    exit 1
}

# Inputs: the corpus must exist; cc is the build toolchain (build.sh).
[ -d "$CORPUS" ] || fail "missing $CORPUS"
command -v cc >/dev/null 2>&1 || fail "cc not found"

# Build the compiler, then every a2 sample for both targets; the
# Linux executables must run and exit with their expected code.
./build.sh || fail "build.sh failed"
mkdir -p "$OUT" || fail "cannot create $OUT"

for src in "$CORPUS"/a2_*.pomeha "$CORPUS"/a3_*.pomeha; do
    [ -f "$src" ] || fail "no a2_*/a3_*.pomeha in $CORPUS"
    name=$(basename "$src" .pomeha)

    expected=$(sed -n 's|^// expected exit: \([0-9][0-9]*\)$|\1|p' "$src" | head -n 1)
    [ -n "$expected" ] || fail "$name: no '// expected exit: N' comment"

    rm -f "$OUT/$name" "$OUT/$name.efi"
    ./build/pomeha --target uefi "$src" -o "$OUT/$name.efi" ||
        fail "compiler failed on $name (uefi)"
    [ -f "$OUT/$name.efi" ] || fail "missing $OUT/$name.efi"
    ./build/pomeha --target linux "$src" -o "$OUT/$name" ||
        fail "compiler failed on $name (linux)"
    chmod +x "$OUT/$name" || fail "cannot make $name executable"

    # Run natively and require the expected exit code; a signal
    # death or a failed exec reports a status that fails the
    # comparison too.
    "$OUT/$name"
    status=$?
    [ "$status" -eq "$expected" ] ||
        fail "$name: exit code $status, expected $expected"
done

echo "corpus_check: PASS"
