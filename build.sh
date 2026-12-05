#!/bin/sh
# Build script for the pomeha compiler.
# Plain POSIX sh and cc only: no make, no third-party build tools.
# Compiles every source in src/, so new compiler modules need no build changes.
# ./build.sh test: build every tests/test_*.c together with all src/*.c
# except src/main.c into build/ and run each binary; any non-zero exit
# fails the run (docs/testing.md, layer 1).
set -e
cd "$(dirname "$0")"

if [ "$1" = "test" ]; then
    mkdir -p build
    status=0
    srcs=""
    for s in src/*.c; do
        if [ "$s" != "src/main.c" ]; then
            srcs="$srcs $s"
        fi
    done
    for t in tests/test_*.c; do
        if [ ! -f "$t" ]; then
            continue
        fi
        bin="build/$(basename "$t" .c)"
        cc -std=c11 -O2 -Wall -Wextra -o "$bin" "$t" $srcs || status=1
    done
    for t in tests/test_*.c; do
        if [ ! -f "$t" ]; then
            continue
        fi
        bin="build/$(basename "$t" .c)"
        if [ -f "$bin" ]; then
            "$bin" || status=1
        fi
    done
    exit $status
fi

mkdir -p build
cc -std=c11 -O2 -Wall -Wextra -o build/pomeha src/*.c
