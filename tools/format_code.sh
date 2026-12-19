#!/usr/bin/env bash

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
UNCRUSTIFY="${REPO_ROOT}/tools/uncrustify"
UNCRUSTIFY_CONFIG="${REPO_ROOT}/uncrustify.cfg"

cd "$REPO_ROOT"

find . \( -path './.git' -o -path './bazel-*' \) -prune -o \
    \( -name '*.h' -o -name '*.hpp' -o -name '*.c' -o -name '*.cc' -o -name '*.cpp' \) \
    -print0 | xargs -0 "$UNCRUSTIFY" -c "$UNCRUSTIFY_CONFIG" --replace --no-backup
