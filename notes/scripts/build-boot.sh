#!/bin/bash
# build-boot.sh NAME [auto] - the one way to make a WP210 iOS boot image (run in WSL).
#
#   bash /mnt/c/Users/artzi123/Downloads/wp210-shim/build-boot.sh 0313w
#   bash /mnt/c/Users/artzi123/Downloads/wp210-shim/build-boot.sh gpu16auto auto
#
# "auto" adds wp210auto=90 to the boot-args (= args-fbbuf1.txt's set): kernel 0204's scripted input test, 90 s
# after every boot (3 rounds of home, swipes, Spotlight, Phone, Control Center; WP210 AUTO lines in the log),
# to compare runs. It gets in the way of normal use: flash a plain image again afterwards.
#
# Takes the kernel from wp210-shim\xnu-kernel.zip and writes wp210-shim\wp210-boot-NAME.img.
# It refuses to build unless every input is the known-good one:
#   - device tree: wp210-bigfirst-wlan-product-gps.adt (in wp210-shim). It has the big cores first, the
#     /arm-io/wlan node and a /product node with the iPhone 8 product-id, gps-capable and maps/navigation
#     (tools/adt-add-product.py --with=gps-capable,maps/navigation, 2026-12-10; MobileGestalt gps and
#     DeviceSupportsNavigation). Without the wlan node launchd never starts wifid (Settings shows Wi-Fi off and
#     the switch does nothing). wp210.adt is WRONG (no wlan node, cores in DT order): 0287 and the
#     first 0313 image (2026-12-09) both broke Wi-Fi in iOS that way. Without /product product-id
#     MobileGestalt knows no model, so locationd has no location providers (Maps: no location).
#     Earlier trees: wp210-bigfirst-wlan-product.adt (f54e7589..., /product without gps-capable and maps),
#     wp210-bigfirst-wlan.adt (09487b77..., no /product).
#   - boot-args: ~/ios-sailfish/args-fbbuf2.txt (586 characters)
#   - stock boot.img from the firmware package
#   - the kernel must contain the "IP clocks" string (a WP210 kernel, not an old download)
# and it checks the payload afterwards (wlan node and boot-args inside).
# When the device tree or the boot-args change on purpose, change the checksums here.
set -euo pipefail

NAME=${1:?usage: build-boot.sh NAME [auto]   (for example 0313w)}
MODE=${2:-}
SHIM=/mnt/c/Users/artzi123/Downloads/wp210-shim
REPO=${REPO:-$HOME/ios-sailfish}
ZIP=$SHIM/xnu-kernel.zip
ADT=$SHIM/wp210-bigfirst-wlan-product-gps.adt
ADT_SHA=25b01de76f5b968a7c23dd3c56cad613e338da82583882b8ab3c62dbc621dac9
ARGS=$REPO/args-fbbuf2.txt
ARGS_SHA=9f73a13fe91d5651488d03dad6041057456fb987b66c209782ea6bc5f1ea2eb0
STOCK=/mnt/c/Users/artzi123/Downloads/OUKITEL_WP210_EEA_V11_20251201/boot.img
STOCK_SHA=74d48f32800d8c3a8e63919bd8383681ab8fd0e949611e231aa7e6842d215aa9
WORK=$HOME/wp210-build/k-$NAME
OUT=$REPO/wp210-boot-$NAME.img

fail() { echo "STOP: $*" >&2; exit 1; }
sha() { sha256sum "$1" | cut -d' ' -f1; }
case "$MODE" in
"" | auto) ;;
*) fail "second argument: nothing, or auto (adds wp210auto=90, the scripted input test)" ;;
esac

for f in "$ZIP" "$ADT" "$ARGS" "$STOCK" "$REPO/tools/mkpayload.py" "$REPO/wp210/loader/build.sh"; do
	[ -f "$f" ] || fail "missing $f"
done
[ "$(sha "$ADT")" = "$ADT_SHA" ] || fail "$ADT is not wp210-bigfirst-wlan-product-gps.adt (sha256 $(sha "$ADT"), want ${ADT_SHA:0:16}...)"
[ "$(sha "$STOCK")" = "$STOCK_SHA" ] || fail "$STOCK is not the stock boot.img (sha256 $(sha "$STOCK"))"
CMDLINE=$(cat "$ARGS")
[ -n "$CMDLINE" ] || fail "$ARGS is empty"
[ ${#CMDLINE} -le 608 ] || fail "boot-args are ${#CMDLINE} characters (limit 608)"
[ "$(printf '%s' "$CMDLINE" | sha256sum | cut -d' ' -f1)" = "$ARGS_SHA" ] ||
	fail "$ARGS is not args-fbbuf2.txt (${#CMDLINE} characters, want 586); if the boot-args changed on purpose, update ARGS_SHA in this script"
echo "ok: device tree wp210-bigfirst-wlan-product-gps.adt, boot-args ${#CMDLINE} characters, stock boot.img"
if [ "$MODE" = auto ]; then
	CMDLINE="$CMDLINE wp210auto=90"
	[ ${#CMDLINE} -le 608 ] || fail "boot-args with wp210auto=90 are ${#CMDLINE} characters (limit 608)"
	echo "ok: + wp210auto=90 (scripted input test 90 s after boot): ${#CMDLINE} characters"
fi

rm -rf "$WORK"
mkdir -p "$WORK"
python3 -m zipfile -e "$ZIP" "$WORK/"
KERNEL=$WORK/kernel.development.sweet
[ -f "$KERNEL" ] || fail "no kernel.development.sweet in $ZIP"
n=$(grep -a -c 'IP clocks' "$KERNEL" || true)
[ "$n" -ge 1 ] || fail "the kernel in $ZIP has no 'IP clocks' string (old or wrong download?)"
echo "ok: kernel $(sha "$KERNEL" | cut -c1-16)... from $(ls -l --time-style=+%Y-%m-%d.%H:%M "$ZIP" | awk '{print $6}')"

cd "$REPO"
python3 tools/mkpayload.py "$KERNEL" "$ADT" "$REPO/payload-$NAME.bin" --cmdline "$CMDLINE"
python3 - "$REPO/payload-$NAME.bin" "$CMDLINE" <<'EOF' || fail "payload check failed"
import struct, sys
p = open(sys.argv[1], 'rb').read()
assert p[:8] == b'SWEETXNU', 'not a SWEETXNU payload'
adt_off, adt_size = struct.unpack_from('<QQ', p, 0x20)
adt = p[adt_off:adt_off + adt_size]
assert b'wlan-pcie,sailfish' in adt, 'the device tree in the payload has no wlan node'
assert bytes.fromhex('a9b014bc70d7a991a4db2d1a541562864426b318') in adt, 'the device tree in the payload has no iPhone 8 product-id'
assert b'gps-capable\0' in adt and b'navigation\0' in adt, 'the device tree in the payload has no gps-capable / maps navigation'
cmd = p[0x48:0x48 + 608].split(b'\0')[0].decode()
assert cmd == sys.argv[2], 'the boot-args in the payload differ'
print('ok: payload has the wlan node, the product-id, gps-capable, maps navigation and the boot-args')
EOF

cd "$REPO/wp210/loader"
bash build.sh "$STOCK" "$REPO/payload-$NAME.bin" "$OUT"
cp "$OUT" "$SHIM/"
echo
echo "built $SHIM/wp210-boot-$NAME.img ($(stat -c %s "$OUT") bytes, sha256 $(sha "$OUT" | cut -c1-16)...)"
echo "next, in cmd:"
echo "  scp wp210-boot-$NAME.img root@192.168.7.2:/var/mobile/"
echo "  ssh root@192.168.7.2 \"wp210-flash --check /var/mobile/wp210-boot-$NAME.img\""
echo "  (only after CHECK PASSED) ssh root@192.168.7.2 \"wp210-flash --install /var/mobile/wp210-boot-$NAME.img\""
echo "  then reboot into it: ssh root@192.168.7.2 \"reboot\""
