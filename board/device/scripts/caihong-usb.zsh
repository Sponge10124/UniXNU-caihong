#!/bin/zsh
# Use the board's ECID even when usbmuxd assigns a temporary device ID.
set -eu
[[ ${UNIXNU_UNIQUE_CHIP_ID:-} =~ '^[[:xdigit:]]{1,16}$' ]] || {
    echo "Source the workspace env.sh first" >&2
    exit 2
}
ids=("${(@f)$(idevice_id -l)}")
matches=()
for id in "${ids[@]}"; do
    [[ -n "$id" ]] || continue
    ecid=$(ideviceinfo -s -u "$id" -k UniqueChipID 2>/dev/null) || continue
    [[ $ecid == $((16#$UNIXNU_UNIQUE_CHIP_ID)) ]] && matches+=("$id")
done
(( ${#matches} == 1 )) || { echo "Expected one Caihong USB device" >&2; exit 1; }
id=$matches[1]
case ${1:-status} in
    id) print -r -- "$id"; exit 0 ;;
    status|restart) ;;
    *) echo "Usage: caihong-usb.zsh [id|status|restart]" >&2; exit 2 ;;
esac
idevicepair -u "$id" validate || exit 1
[[ $(ideviceinfo -u "$id" -k BuildVersion) == 24A446 ]] || exit 1
if [[ ${1:-status} == restart ]]; then
    serial=${OPD_FASTBOOT_SERIAL:-}
    [[ -n "$serial" ]] || { echo "Set OPD_FASTBOOT_SERIAL=<fastboot serial> to use restart" >&2; exit 2; }
    devices=$(fastboot devices) || exit 1
    [[ -z "$devices" ]] || exit 1
    started=$SECONDS
    idevicediagnostics -u "$id" restart || exit 1
    echo "Restart requested. Waiting for Caihong hardware Fastboot." >&2
    switched=0
    for attempt in {1..65}; do
        sleep 2
        devices=$(fastboot devices) || exit 1
        [[ -n "$devices" ]] || continue
        [[ "$devices" =~ "^${serial}[[:space:]]+fastboot$" ]] || exit 1
        mode=$(fastboot -s "$serial" getvar is-userspace 2>&1) || exit 1
        if print -r -- "$mode" | grep -qx 'is-userspace: no'; then
            echo "Caihong hardware Fastboot verified after $(( SECONDS - started ))s" >&2
            exit 0
        fi
        print -r -- "$mode" | grep -qx 'is-userspace: yes' || exit 1
        if (( ! switched )); then
            echo "Caihong FastbootD detected after $(( SECONDS - started ))s" >&2
            fastboot -s "$serial" reboot bootloader || exit 1
            switched=1
        fi
    done
    echo "Restart unverified. No hardware Fastboot after 65 polls." >&2
    exit 1
else
    ideviceinfo -u "$id" -k UniqueDeviceID
fi
