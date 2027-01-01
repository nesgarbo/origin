#!/bin/bash
# tests/logtail/run.sh : builds the test of which log lines are shared (src/core/logtail.h) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address} -I"$ROOT/src" \
  "$ROOT/tests/logtail/logtail_test.c" -o "$ROOT/build/logtail_test"
"$ROOT/build/logtail_test"
