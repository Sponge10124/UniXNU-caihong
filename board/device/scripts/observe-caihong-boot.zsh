#!/bin/zsh
# Read-only, for a paired device. Save only board and display diagnostics.
set -eu
if [[ -z ${UNIXNU_UNIQUE_CHIP_ID:-} ]]; then
    source "${0:A:h}/../../env.sh"
fi
udid=""
dest=$1
mkdir -p "$dest"
for attempt in {1..60}; do
    udid=$(zsh "${0:A:h}/caihong-usb.zsh" id 2>/dev/null || true)
    if [[ -n "$udid" && "$udid" != *$'\n'* ]]; then
        if idevicepair -u "$udid" validate >/dev/null 2>&1; then
            ideviceinfo -u "$udid" -q com.apple.mobile.battery | tee "$dest/battery.txt"
            perl -e 'alarm 18; exec @ARGV' idevicesyslog -u "$udid" 2>&1 |
              grep -Ei 'caihong-(batt|adsp|perf|metal):|CaihongAnnibaleMetal:|NativeAdrenoMetal|native-metal:|Turnip|libvulkan_freedreno|annibale_drm:|rwa\[|DISPLAY\[|DISPLAY REJ:|backboardd.*(crash|exit reason)' |
              tee "$dest/display.log"
            exit 0
        fi
        if [[ ! -e "$dest/pair-pending" ]]; then
            echo "Waiting for device trust" | tee "$dest/pair-pending"
        fi
    fi
    sleep 2
done
echo "No paired USB session within 120 seconds" >&2
exit 1
