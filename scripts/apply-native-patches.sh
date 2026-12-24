#!/usr/bin/env bash
# Apply the submodule patches of a build for a computer with 64-bit addresses,
# after `git submodule update --init`. Safe to re-run.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

apply_one() {
  local sub="$1" patch="$2"
  if git -C "$sub" apply --reverse --check "$patch" 2>/dev/null; then
    echo "  already applied: $sub ($(basename "$patch"))"
    return 0
  fi
  echo "  applying: $sub ($(basename "$patch"))"
  git -C "$sub" apply "$patch"
}

apply_one syn68k "$ROOT/patches/native/syn68k.patch"
# Its .clang-format names a key twice: a clang-format that is installed then
# writes empty headers.
apply_one multiversal "$ROOT/patches/wasm/multiversal.patch"
