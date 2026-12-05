#!/bin/sh
# Build script for the pomeha compiler.
# Plain POSIX sh and cc only: no make, no third-party build tools.
# Compiles every source in src/, so new compiler modules need no build changes.
set -e
cd "$(dirname "$0")"
mkdir -p build
cc -std=c11 -O2 -Wall -Wextra -o build/pomeha src/*.c
