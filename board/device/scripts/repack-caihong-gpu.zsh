#!/bin/zsh
# Usage: zsh scripts/repack-caihong-gpu.zsh snapmetal battery-snap-v2 kernel
#        zsh scripts/repack-caihong-gpu.zsh annibale-fixed battery-annibale-v2
set -eu
cd "${0:A:h:h:h}"
source ./env.sh
unset UNIXNU_TRUST_CACHE
export PATH="/opt/homebrew/opt/rustup/bin:$HOME/.cargo/bin:$PATH"
cd "$UNIXNU_ROOT"
os=ipados-27.0.1-24A446
out="$UNIXNU_ROOT/out/caihong/$os/caihong_ipados27"
bundle="$UNIXNU_DEVICE/out/$1-bundle"
dest="$UNIXNU_DEVICE/out/recovery/$2"
shift 2
common=(-D "$UNIXNU_DEVICE" --os "$os" --uefi "$UNIXNU_UEFI")
python3 ./unixnu build "${common[@]}" -j "$JOBS" --unique-chip-id "$UNIXNU_UNIQUE_CHIP_ID" \
  --data-ramdisk "$out/runtime/data.dbr" --gpu-addon "$bundle/gpuaddon.bin" \
  --owner-trust-cache "$bundle/owner-trust.bundle" "$@" payload
python3 ./unixnu bootimg "${common[@]}" --dtb "$UNIXNU_DTB"
mkdir -p "$dest"
cp "$out"/boot/boot.{img,json} "$out/payload/payload.json" "$dest/"
shasum -a 256 "$dest/boot.img"
