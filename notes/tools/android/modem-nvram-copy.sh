#!/system/bin/sh
# wp210: copy the modem's NVRAM folders from Android into one tar, for sweetfsd on the iOS side.
# Run as root on Android:
#   adb push modem-nvram-copy.sh /data/local/tmp/
#   adb shell "su -c 'sh /data/local/tmp/modem-nvram-copy.sh'"
#   adb pull /data/local/tmp/modem-nv.tar
#   adb shell "su -c 'rm -f /data/local/tmp/modem-nv.tar'"
# Read only for Android's own files (cp from them, nothing written back). The tar holds the IMEI and the
# RF calibration: keep it on your PC and the phone only, never on GitHub. This script prints only names,
# counts and sizes, never any content.
#
# Layout inside the tar = sweetfsd's drive folders (root /var/mobile/modem/nv on iOS):
#   nvdata/md      <- /mnt/vendor/nvdata/md      (Z:)
#   protect_f/md   <- /mnt/vendor/protect_f/md   (X:)
#   protect_s/md   <- /mnt/vendor/protect_s/md   (Y:)
#   nvdata/md_cmn  <- /mnt/vendor/nvdata/md_cmn  (V:)
#   mdlpm          <- /data/vendor/mdlpm         (U:)
#   mdota          <- /vendor/etc/mdota          (T:)
#   nvcfg          <- /mnt/vendor/nvcfg          (S:)
#   etc_md         <- /vendor/etc/md             (R:)
#   data_de_md     <- /data/vendor_de/md         (Q:)
# (W: /vendor/firmware is left out: it is large and the modem's first boot under iOS will show whether
# it asks for anything there.)
S=/data/local/tmp/modem-nv
OUT=/data/local/tmp/modem-nv.tar
rm -rf "$S" "$OUT"
mkdir -p "$S/nvdata" "$S/protect_f" "$S/protect_s"
copy() {
	src=$1
	dst=$2
	if [ -d "$src" ]; then
		mkdir -p "$(dirname "$S/$dst")"
		cp -a "$src" "$S/$dst" 2>/dev/null || cp -r "$src" "$S/$dst"
		n=$(find "$S/$dst" -type f | wc -l)
		kb=$(du -sk "$S/$dst" | cut -f1)
		echo "copied $src -> $dst: $n files, $kb KiB"
	else
		echo "missing $src (skipped)"
	fi
}
copy /mnt/vendor/nvdata/md nvdata/md
copy /mnt/vendor/protect_f/md protect_f/md
copy /mnt/vendor/protect_s/md protect_s/md
copy /mnt/vendor/nvdata/md_cmn nvdata/md_cmn
copy /data/vendor/mdlpm mdlpm
copy /vendor/etc/mdota mdota
copy /mnt/vendor/nvcfg nvcfg
copy /vendor/etc/md etc_md
copy /data/vendor_de/md data_de_md
echo "===== top folders of nvdata/md (names only) ====="
ls "$S/nvdata/md" 2>/dev/null | head -40
ls "$S/nvdata/md/NVRAM" 2>/dev/null | head -40
cd "$S" || exit 1
tar -cf "$OUT" . || { echo "tar failed"; exit 1; }
cd /
rm -rf "$S"
chmod 644 "$OUT"
ls -l "$OUT"
sha256sum "$OUT" 2>/dev/null | cut -c1-16
echo "done: now adb pull $OUT (then delete it on the phone)"
