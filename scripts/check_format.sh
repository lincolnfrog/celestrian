#!/bin/bash
# clang-format, on CHANGED LINES ONLY (.clang-format: Google style).
#
#   scripts/check_format.sh [<base>]     check HEAD against <base>
#                                        (default: origin/main)
#   scripts/check_format.sh --fix [<base>]   reformat those lines in the
#                                        working tree instead
#
# Most of the tree predates the style file, so a whole-tree check would
# demand a reformat of nearly every file. This holds new and edited code
# to the style and leaves untouched lines alone. CI runs it on every PR.
set -euo pipefail
cd "$(dirname "$0")/.."

FIX=0
if [ "${1:-}" = "--fix" ]; then FIX=1; shift; fi
BASE="${1:-origin/main}"
BASE="$(git merge-base "$BASE" HEAD)"
GCF=("${GIT_CLANG_FORMAT:-git-clang-format}" --binary "${CLANG_FORMAT:-clang-format}")
PATHS=(-- '*.cc' '*.cpp' '*.h' '*.hpp')

if [ "$FIX" = 1 ]; then
    "${GCF[@]}" --force "$BASE" "${PATHS[@]}"
    exit 0
fi

OUT="$("${GCF[@]}" --diff "$BASE" HEAD "${PATHS[@]}" || true)"
if [ -z "$OUT" ] || echo "$OUT" | grep -qE '^(no modified files|clang-format did not modify any files)'; then
    echo "clang-format: changed lines are formatted."
    exit 0
fi
echo "$OUT"
echo
echo "clang-format: the lines above need formatting. Fix them with:"
echo "    scripts/check_format.sh --fix"
exit 1
