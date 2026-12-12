#!/bin/sh
# T62: build and run the test_sema_limits suite on its own, the same way
# `build.sh test` builds every unit test (docs/testing.md, layer 1).
set -e
exec sh "$(dirname "$0")/../build.sh" test test_sema_limits
