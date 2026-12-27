#!/usr/bin/env bash
# Build only the macOS kernel. No packaging or device access.
set -euo pipefail
cd "$(dirname "$0")/.."
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=false
profile=macos-27.3-26C5035r
args=(-D . --os "$profile")
log=../UniXNU/out/muyu/$profile/muyu-macos/logs
mkdir -p "$log"
{
    python3 ../UniXNU/scripts/linux/setup-toolchain.py --check
    # Fail early if an existing installation predates the XNU 12377 qualifier.
    "${UNIXNU_TOOLCHAIN:-/opt/unixnu-linux}/llvm/bin/clang" -target arm64e-apple-ios27.0 \
        -x c -fsyntax-only - <<'C'
void * __ptrauth(2, 1, 0, "authenticates-null-values") slot;
C
    python3 ../UniXNU/unixnu defconfig muyu-macos_defconfig "${args[@]}"
    python3 ../UniXNU/unixnu tree "${args[@]}"
    python3 scripts/check-muyu-macos.py --patches
    python3 ../UniXNU/unixnu kernel "${args[@]}" --skip-prelink -j "${JOBS:-8}"
    python3 scripts/check-muyu-kernel.py "$log/.."
} 2>&1 | tee "$log/muyu-native-$(date +%Y%m%d-%H%M%S).log"
