#!/bin/sh
# T63: --dump-ast deep-type regression check.
#
# Builds the compiler, generates a .pomeha source whose declarations carry
# very deeply nested type text — a pointer chain DEPTH levels deep, so the
# deepest printed type is DEPTH '*' characters plus "i32" — and runs
# `build/pomeha --dump-ast` on it. The check exits nonzero unless the
# compiler exits 0 and prints bounded output: at least one line, no line
# longer than LINE_CAP characters, at most TOTAL_CAP characters in total.
# This pins the bounded print_type/type_cat behavior of src/main.c
# (TYPE_BUF with explicit truncation) from outside the compiler.

cd "$(dirname "$0")/.." || exit 1

LINE_CAP=4096    # no single dump line may exceed this
TOTAL_CAP=262144 # the whole dump stays inside this fixed cap
DEPTH=100        # pointer levels per type; parser caps nesting at 128 (main.c)
TIMEOUT=60       # seconds; a hung compiler is a failed check, not a hung wave

fail()
{
    printf 'dumpast_check: %s\n' "$1" >&2
    exit 1
}

# 1. Build the compiler.
sh build.sh || fail "build.sh failed"
[ -x build/pomeha ] || fail "build/pomeha missing after build.sh"

# 2. Generate the deep-type source in a scratch directory. Every local is
# consumed by the next declaration (address-of chain), so the program is
# sema-clean even under strict unused-variable diagnostics.
tmp=$(mktemp -d) || fail "mktemp -d failed"
trap 'rm -rf "$tmp"' EXIT
trap 'rm -rf "$tmp"; exit 1' INT TERM

src="$tmp/deep_types.pomeha"
{
    echo 'fn main() -> i32 {'
    echo '    let v0: i32 = 0;'
    stars=
    i=1
    while [ "$i" -le "$DEPTH" ]; do
        stars="*$stars"
        echo "    let v$i: ${stars}i32 = &v$((i - 1));"
        i=$((i + 1))
    done
    # w peels all DEPTH pointer levels, so the deepest type text really
    # reaches the AST printer.
    echo "    let w: i32 = ${stars}v$DEPTH;"
    echo '    return w;'
    echo '}'
} > "$src" || fail "cannot write $src"

# 3. Run --dump-ast and require exit 0.
dump="$tmp/dump.txt"
errs="$tmp/err.txt"
if command -v timeout >/dev/null 2>&1; then
    timeout "$TIMEOUT" build/pomeha --dump-ast "$src" > "$dump" 2> "$errs"
else
    build/pomeha --dump-ast "$src" > "$dump" 2> "$errs"
fi
status=$?
[ "$status" -eq 0 ] || fail "--dump-ast exited $status, expected 0; stderr: $(cat "$errs")"

# 4. The dump must be printed and stay inside the fixed caps.
[ -s "$dump" ] || fail "--dump-ast exited 0 but printed nothing"
if ! awk -v cap="$LINE_CAP" 'length($0) > cap { exit 1 }' "$dump"; then
    fail "--dump-ast printed a line longer than $LINE_CAP characters"
fi
size=$(wc -c < "$dump")
[ "$size" -le "$TOTAL_CAP" ] || fail "--dump-ast printed $size bytes, total cap is $TOTAL_CAP"

printf 'dumpast_check: OK (%s bytes, %s pointer levels deep)\n' "$size" "$DEPTH"
exit 0
