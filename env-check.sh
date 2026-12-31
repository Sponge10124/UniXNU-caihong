#!/usr/bin/env bash
set -euo pipefail

echo "=== OPD2404 iPadOS 27.0.1 (24A446) Workspace Environment Check ==="
ROOT="$(cd "$(dirname "$0")" && pwd)"
echo "Workspace root: $ROOT"
echo "Host OS / Arch: $(uname -s) $(uname -m)"

missing=0

check_cmd() {
    local name="$1" hint="$2"
    if command -v "$name" >/dev/null 2>&1; then
        printf "  [OK]   %-18s -> %s\n" "$name" "$(command -v "$name")"
    else
        printf "  [MISS] %-18s (install: %s)\n" "$name" "$hint"
        missing=$((missing + 1))
    fi
}

check_cmd python3 "brew install python"
check_cmd clang "xcode-select --install"
check_cmd xcrun "Install Xcode from App Store"
check_cmd codesign "Install Xcode Command Line Tools"
check_cmd cargo "curl https://sh.rustup.rs -sSf | sh"
check_cmd rustup "curl https://sh.rustup.rs -sSf | sh"
check_cmd mcopy "brew install mtools"
check_cmd mformat "brew install mtools"
check_cmd mtype "brew install mtools"
check_cmd dtc "brew install dtc"
check_cmd fdtget "brew install dtc"
check_cmd 7zz "brew install sevenzip"
check_cmd aea "macOS built-in (/usr/bin/aea)"
check_cmd ipsw "brew install blacktop/tap/ipsw"
check_cmd fastboot "brew install android-platform-tools"
check_cmd idevicesyslog "brew install libimobiledevice"

# Check iPhoneOS SDK
if sdk=$(xcrun --sdk iphoneos --show-sdk-path 2>/dev/null); then
    printf "  [OK]   %-18s -> %s\n" "iphoneos SDK" "$sdk"
else
    printf "  [MISS] %-18s (Install Xcode with iOS Platform SDK)\n" "iphoneos SDK"
    missing=$((missing + 1))
fi

# Check Homebrew LLVM
llvm_bin=""
for cand in "${LLVM_BIN:-}" "/opt/homebrew/opt/llvm/bin" "/usr/local/opt/llvm/bin"; do
    if [[ -n "$cand" && -x "$cand/llvm-objcopy" ]]; then
        llvm_bin="$cand"
        break
    fi
done
if [[ -z "$llvm_bin" ]] && command -v brew >/dev/null 2>&1; then
    cand="$(brew --prefix llvm 2>/dev/null || true)/bin"
    [[ -x "$cand/llvm-objcopy" ]] && llvm_bin="$cand"
fi
if [[ -n "$llvm_bin" ]]; then
    printf "  [OK]   %-18s -> %s\n" "Homebrew LLVM" "$llvm_bin"
else
    printf "  [MISS] %-18s (install: brew install llvm)\n" "Homebrew LLVM"
    missing=$((missing + 1))
fi

# Check Rust toolchains & rust-src (needed for -Z build-std on arm64e-apple-ios)
if command -v rustup >/dev/null 2>&1; then
    echo ""
    echo "Installed Rust toolchains:"
    rustup toolchain list | sed 's/^/  /'
    echo "Installed Rust targets (active toolchain):"
    rustup target list --installed | sed 's/^/  /'
    has_rust_src=0
    while IFS= read -r tc_line; do
        tc="${tc_line%% *}"
        [[ -z "$tc" ]] && continue
        if rustup component list --installed --toolchain "$tc" 2>/dev/null | grep -q rust-src; then
            echo "  [OK]   rust-src           -> installed on $tc"
            has_rust_src=1
        fi
    done < <(rustup toolchain list)
    if [[ $has_rust_src -eq 0 ]]; then
        echo "  [WARN] rust-src component not installed on any toolchain (for arm64e: rustup component add rust-src --toolchain nightly)"
    fi
fi

echo ""
if [[ $missing -eq 0 ]]; then
    echo "PASS: Core build environment looks ready on this Mac!"
else
    echo "WARN: $missing required tool(s) missing. Install them before building."
    exit 1
fi
