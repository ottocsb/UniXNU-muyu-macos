#!/usr/bin/env bash
# Stage the pinned framework installer with the additional XNU 12377 Clang patch.
set -euo pipefail
cd "$(dirname "$0")/.."
stage=$(mktemp -d)
trap 'rm -rf -- "$stage"' EXIT
cp -R ../UniXNU/scripts/linux "$stage/"
cat patches/linux/clang-ptrauth-null.patch >> "$stage/linux/llvm-xnu-builtin-type.patch"
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=false
python3 "$stage/linux/setup-toolchain.py" -j "${JOBS:-8}"
