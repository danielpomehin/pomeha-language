#!/bin/sh
# Build script for the pomeha compiler.
# Plain POSIX sh and cc only: no make, no third-party build tools.
# Compiles every source in src/, so new compiler modules need no build changes.
# ./build.sh test [name]: every suite tests/test_*.c or tests/test_*/*.c is built
# together with src/*.c (except the driver src/main*.c) and run; any non-zero
# exit fails the run (docs/testing.md, layer 1).
set -e
cd "$(dirname "$0")"

if [ "$1" = "test" ]; then
    mkdir -p build
    status=0
    srcs=""
    for s in src/*.c; do
        case "$s" in
            src/main.c|src/main_*.c) ;;
            *) srcs="$srcs $s" ;;
        esac
    done
    for t in tests/${2:-test_*}.c tests/${2:-test_*}/; do
        if [ -f "$t" ]; then
            name=$(basename "$t" .c)
            files="$t"
        elif [ -d "$t" ]; then
            name=$(basename "$t")
            files="${t}*.c"
        else
            continue
        fi
        rm -f "build/$name"
        cc -std=c11 -O2 -Wall -Wextra -o "build/$name" $files $srcs && "build/$name" || status=1
    done
    exit $status
fi

mkdir -p build
cc -std=c11 -O2 -Wall -Wextra -o build/pomeha src/*.c
