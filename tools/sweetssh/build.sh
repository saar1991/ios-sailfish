#!/bin/bash
# WP210: SSH server and tools for iOS 16 arm64 (macOS runner with Xcode).
# Out: $OUT/sweetssh-bundle.bin (see pack.py) and the binaries.
set -euxo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-$PWD/sweetssh-out}
W=${W:-$PWD/sweetssh-work}
mkdir -p "$OUT/bin" "$OUT/scripts" "$W"
SDK=$(xcrun -sdk iphoneos --show-sdk-path)
export CC="$(xcrun -sdk iphoneos -f clang) -arch arm64 -isysroot $SDK -miphoneos-version-min=16.0"
export CFLAGS="-Os -Werror=unguarded-availability-new"
HOSTCC="xcrun -sdk macosx clang"
# one-word compiler for toybox's scripts
cat > "$W/ios-cc" <<C
#!/bin/sh
exec $CC "\$@"
C
chmod +x "$W/ios-cc"
# macOS headers the iOS SDK leaves out (toybox)
mkdir -p "$W/compat/sys"
cat > "$W/compat/sys/disk.h" <<'D'
#include <sys/ioctl.h>
#include <stdint.h>
#define DKIOCGETBLOCKSIZE  _IOR('d', 24, uint32_t)
#define DKIOCGETBLOCKCOUNT _IOR('d', 25, uint64_t)
D
HOST=aarch64-apple-darwin

# --- dropbear (server, scp, key tool) ---
cd "$W"
git clone -q --depth 1 --branch "${DROPBEAR_TAG:-DROPBEAR_2026.94}" https://github.com/mkj/dropbear.git
cd dropbear
python3 "$HERE/patch-dropbear.py" .
cp "$HERE/localoptions.h" localoptions.h
cp "$HERE/localoptions.h" src/localoptions.h
# syslog stays: without it dropbear has no -E (log to stderr), which the shim passes
./configure --host=$HOST --disable-zlib --disable-lastlog --disable-utmp --disable-utmpx \
    --disable-wtmp --disable-wtmpx --disable-pututline --disable-pututxline \
    --disable-pam --enable-static=no
make -j8 PROGRAMS="dropbear dbclient dropbearkey scp" MULTI=0
cp dropbear dbclient dropbearkey scp "$OUT/bin/"

# --- dash: /bin/sh ---
cd "$W"
curl -fsSL -o dash.tgz "http://gondor.apana.org.au/~herbert/dash/files/dash-${DASH_VERSION:-0.5.12}.tar.gz"
tar xzf dash.tgz && cd dash-*/
# strchrnul is iOS 18.4+: dash's own fallback instead
# (dash's static fallback inherits the SDK's availability note: warning only)
CFLAGS="-Os" ./configure --host=$HOST CC_FOR_BUILD="$HOSTCC" ac_cv_func_strchrnul=no
make -j8 CFLAGS="-Os"
cp src/dash "$OUT/bin/sh"

# --- toybox: ls, cp, cat, ps, ... (best effort) ---
cd "$W"
if git clone -q --depth 1 --branch "${TOYBOX_TAG:-0.8.15}" https://github.com/landley/toybox.git; then
	cd toybox
	# toybox's scripts need GNU sed
	brew install gnu-sed >/dev/null 2>&1 || true
	export PATH="$(brew --prefix gnu-sed)/libexec/gnubin:$PATH"
	if make macos_defconfig HOSTCC="$HOSTCC" CC="$W/ios-cc" && \
	    sed -i 's/^CONFIG_READAHEAD=y/# CONFIG_READAHEAD is not set/' .config && \
	    sed -i -e 's/^# CONFIG_DD is not set/CONFIG_DD=y/' -e 's/^# CONFIG_TR is not set/CONFIG_TR=y/' \
	        -e 's/^# CONFIG_SYNC is not set/CONFIG_SYNC=y/' .config && \
	    grep -E '^CONFIG_(DD|TR|SYNC)=y' .config && \
	    make -j8 toybox HOSTCC="$HOSTCC" CC="$W/ios-cc" CFLAGS="$CFLAGS -I$W/compat" LDFLAGS="" NOSTRIP=1; then
		cp toybox "$OUT/bin/toybox"
	else
		echo "TOYBOX FAILED" | tee "$OUT/toybox-failed.txt"
	fi
fi

# --- OpenSSH sftp-server, for SFTP clients (Windows' scp uses SFTP; best effort) ---
cd "$W"
if curl -fsSL -o openssh.tgz "https://cdn.openbsd.org/pub/OpenBSD/OpenSSH/portable/openssh-${OPENSSH_VERSION:-10.2p1}.tar.gz"; then
	tar xzf openssh.tgz && cd openssh-*/
	# a MacTypes.h typedef has the same name
	perl -pi -e 's/\bHandle\b/SftpHandle/g' sftp-server.c
	if ./configure --host=$HOST --without-openssl --without-zlib --disable-strip ac_cv_func_getentropy=no \
	    --without-pam --without-selinux && make -j8 sftp-server; then
		cp sftp-server "$OUT/bin/sftp-server"
	else
		echo "SFTP-SERVER FAILED" | tee "$OUT/sftp-failed.txt"
	fi
fi

# --- ps and dmesg (iOS has none; toybox's are Linux-only) ---
$CC $CFLAGS -o "$OUT/bin/ps" "$HERE/ps.c"
$CC $CFLAGS -o "$OUT/bin/dmesg" "$HERE/dmesg.c"
$CC $CFLAGS -o "$OUT/bin/reboot" "$HERE/reboot.c"
# scripts (signed below like the rest: codesign skips nothing on plain files)
cp "$HERE/wp210-flash" "$HERE/sweetlog" "$OUT/scripts/"

# --- sign (ad hoc; the kernel's AMFI is permissive, entitlements for good measure) ---
cat > "$W/ent.plist" <<'P'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>platform-application</key><true/>
<key>com.apple.private.security.no-sandbox</key><true/>
<key>com.apple.private.skip-library-validation</key><true/>
</dict></plist>
P
for b in "$OUT"/bin/*; do
	codesign -f -s - --entitlements "$W/ent.plist" "$b"
	file "$b"
done

# --- nothing may import a function iOS 16 lacks (it would be a NULL weak import) ---
for b in "$OUT"/bin/*; do
	if xcrun nm -u "$b" | grep -E '_(strchrnul|getentropy)$'; then
		echo "$b imports an iOS 17+ function" >&2
		exit 1
	fi
done

# --- bundle ---
args=()
for b in "$OUT"/bin/*; do args+=("bin/$(basename "$b")=$b:755"); done
for b in "$OUT"/scripts/*; do args+=("bin/$(basename "$b")=$b:755"); done
args+=("bin/poweroff=@reboot")
if [ -f "$OUT/bin/toybox" ]; then
	for t in ls cp mv rm mkdir rmdir cat chmod chown chgrp ln ps kill killall df du head tail grep egrep \
	    sed find xargs tar gzip gunzip zcat md5sum sha1sum sha256sum touch uname date sleep wc sort uniq \
	    hexdump xxd od dmesg mount umount free top env id whoami which file stat less more clear dd sync \
	    tee cut tr basename dirname realpath readlink true false echo printf test seq yes nl cmp diff \
	    pwd hostname uptime nproc printenv time timeout watch strings base64 truncate mktemp split \
	    lsof netstat ifconfig ping nc vi; do
		[ -e "$OUT/bin/$t" ] || args+=("bin/$t=@toybox")
	done
fi
python3 "$HERE/pack.py" "$OUT/sweetssh-bundle.bin" "${args[@]}"
ls -l "$OUT" "$OUT/bin"
shasum -a 256 "$OUT/sweetssh-bundle.bin"
wc -c < "$OUT/sweetssh-bundle.bin"
