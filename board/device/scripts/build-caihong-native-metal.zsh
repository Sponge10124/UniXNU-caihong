#!/bin/zsh
# Rebuild the local iPadOS 24A446 candidate from the frozen CPU v3 experiment.
set -eu
device=${0:A:h:h}
root=${device:h}
source "$root/env.sh"
unset UNIXNU_TRUST_CACHE
ref="$root/ref/breezeczz-UniXNU-caihong"
[[ $(git -C "$ref" rev-parse HEAD) == d6e55af82d1837190fa1b8ce22e22ba328f6c66d ]] || exit 1
cd "$device/out/recovery"
work=$(mktemp -d "$PWD/caihong-native-r3.XXXXXX")
echo "$work"
(cd caihong-cpu-0130-v3 && cp -R source build.py prelink.py pack.py test-*.py test-lease.cpp test-dma.zsh stock.py station.py room.py "$work/")
cd "$work"
mkdir native-check prelink-verified metal metal/display metal/display/{AdrenoMetal,GopFramebuffer}
patch -s -F0 -p1 < "$device/patches/caihong-v424.patch"
cp pack.py pack-native.py
cp -R "$ref/drivers/PadNativeMetal" metal/
cp "$ref/toolchain/pad_rust_arm64e.cpp" metal/pac.cpp
old=../caihong-portrait-charge-bottom-20261216-0726/source
cp "$UNIXNU_ROOT/drivers/AdrenoMetal/GpuScanoutClient.h" "$old"/AdrenoMetal/{GpuScanoutPresenter,CaihongPortraitAir}.h metal/display/AdrenoMetal/
cp "$UNIXNU_ROOT/drivers/GopFramebuffer/NativeHalfCodes.h" "$old"/GopFramebuffer/{NativeGOPWire,CaihongPortrait}.h metal/display/GopFramebuffer/
patch -s -F0 -p1 < "$device/patches/caihong-native-metal-ios.patch"
if [[ ${1:-} == --prepare-only ]]; then exit 0; fi
python3 -B build.py
python3 -B test-v424.py
zsh test-vm.zsh
python3 -B prelink.py
(
 cd metal
 export PATH="$HOME/.rustup/toolchains/1.98.0-aarch64-apple-darwin/bin:$PATH"
 /usr/bin/clang++ $(llvm-config --cxxflags) -O2 pac.cpp $(llvm-config --ldflags --libs --system-libs) -o pac
 export SDKROOT=$(xcrun -sdk iphoneos --show-sdk-path) RUSTC_BOOTSTRAP=1 IPHONEOS_DEPLOYMENT_TARGET=27.0
 (cd PadNativeMetal && cargo -Z build-std=std,panic_unwind rustc --offline --release --locked --manifest-path rust/native-metal-v2-ffi/Cargo.toml --target arm64e-apple-ios --lib -- --emit=llvm-bc -Csave-temps)
 for step in auth compile link bundle; do python3 -B "$step.py" cpp objc; done
)
python3 -B pack-native.py native-metal
(cd native-metal && shasum -a 256 -c SHA256SUMS)
echo "$work/native-metal/boot.img"
