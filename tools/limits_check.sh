#!/bin/sh
# T62: build tests/test_sema_limits.c and run it the same way build.sh
# test builds every unit test (docs/testing.md, layer 1): one cc
# invocation over the test file plus every src/*.c except src/main.c,
# then run the binary. Nonzero exit on a compile or run failure.
set -e
cd "$(dirname "$0")/.."

mkdir -p build
srcs=""
for s in src/*.c; do
    if [ "$s" != "src/main.c" ]; then
        srcs="$srcs $s"
    fi
done
cc -std=c11 -O2 -Wall -Wextra -o build/test_sema_limits tests/test_sema_limits.c $srcs
build/test_sema_limits
