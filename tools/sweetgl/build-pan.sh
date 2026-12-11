#!/bin/bash
# wp210: build sweetgl.dylib with Mesa panfrost (Mali-G610, v10 CSF) for iOS 16 arm64, over the SweetMali GPU
# service (sweet_panthor.c), and sweetgl-pan-test. Runs on macOS with Xcode (.github/workflows/sweetgl-pan.yml):
#
#   MESA_SRC=mesa (with mesa-pan.patch applied and src/panfrost/libpan/ generated sources) tools/sweetgl/build-pan.sh
#     -> tools/sweetgl/out-pan/{sweetgl.dylib,sweetgl-pan-test}
#
# SWEETGL_STAGE=libs stops after Mesa's static libraries. Compile errors of every Mesa file go to
# out-pan/build-errors.txt (ninja -k 0), so one run shows them all.
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd)
M=${MESA_SRC:?set MESA_SRC to a Mesa source tree}
B=${MESA_BUILD:-$H/../../research/mesa-ios-pan}
O=$H/out-pan
STAGE=${SWEETGL_STAGE:-all}
mkdir -p "$O"

SDK=$(xcrun -sdk iphoneos --show-sdk-path)
CC_=$(xcrun -sdk iphoneos -f clang)
CXX_=$(xcrun -sdk iphoneos -f clang++)
AR_=$(xcrun -sdk iphoneos -f ar)
STRIP_=$(xcrun -sdk iphoneos -f strip)
FLAGS="'-arch', 'arm64', '-isysroot', '$SDK', '-miphoneos-version-min=16.0'"
cat > "$O/ios-cross.txt" <<CROSS
[binaries]
c = ['$CC_', $FLAGS]
cpp = ['$CXX_', $FLAGS]
objc = ['$CC_', $FLAGS]
ar = '$AR_'
strip = '$STRIP_'
pkg-config = 'false'

[built-in options]
c_args = ['-I$H/include']
cpp_args = ['-I$H/include']

[host_machine]
system = 'darwin'
subsystem = 'ios'
cpu_family = 'aarch64'
cpu = 'arm64'
endian = 'little'
CROSS

if [ ! -f "$B/build.ninja" ]; then
	(cd "$M" && meson setup "$B" --cross-file "$O/ios-cross.txt" \
		--buildtype=release -Db_ndebug=true -Ddefault_library=static \
		-Dplatforms= -Degl=disabled -Dglx=disabled -Dgbm=disabled \
		-Dgallium-drivers=panfrost -Dvulkan-drivers= \
		-Dllvm=disabled -Dgles1=disabled -Dgles2=enabled -Dopengl=true \
		-Dzstd=disabled -Dzlib=disabled -Dexpat=disabled -Dxmlconfig=disabled \
		-Dvalgrind=disabled -Dlibunwind=disabled -Dlmsensors=disabled \
		-Dbuild-tests=false -Dshader-cache=disabled -Dperfetto=false \
		-Dgallium-va=disabled -Dgallium-rusticl=false -Dtools= \
		-Dhtml-docs=disabled -Ddisplay-info=disabled -Dteflon=false)
fi

# every static library the configuration defines (panfrost's per-arch ones, compiler, genxml, kmod, ...)
python3 -I -c '
import json, subprocess, sys
t = json.loads(subprocess.check_output(["meson", "introspect", sys.argv[1], "--targets"]))
for x in t:
    if x["type"] == "static library":
        for f in x["filename"]:
            # not the glsl/glcpp "standalone" libraries (the offline compiler stubs of Mesa functions)
            if "standalone" not in f.split("/")[-1]:
                print(f)
' "$B" > "$O/static-libs.txt"
echo "$(wc -l < "$O/static-libs.txt") static libraries"
REL=$(python3 -I -c 'import os,sys; b=sys.argv[1]; print(" ".join(os.path.relpath(l.strip(), b) for l in open(sys.argv[2])))' "$B" "$O/static-libs.txt")
set +e
(cd "$B" && ninja -k 0 $REL) > "$O/ninja.log" 2>&1
NINJA=$?
set -e
grep -E "error:|FAILED:|undefined|fatal" "$O/ninja.log" | head -400 > "$O/build-errors.txt" || true
echo "ninja exit $NINJA; $(grep -c 'FAILED:' "$O/ninja.log" || true) failed edges"
if [ "$NINJA" -ne 0 ]; then
	grep -B2 -A12 "FAILED:" "$O/ninja.log" | head -600 || true
	exit 1
fi
[ "$STAGE" = libs ] && exit 0

nm -g "$B/src/mesa/glapi/glapi/libglapi_bridge.a" > "$O/bridge.nm"
CC="xcrun -sdk iphoneos clang -arch arm64 -miphoneos-version-min=16.0"
INC="-I$H/include -I$H/../sweetmali -I$M/include -I$M/src -I$M/src/mesa -I$M/src/mapi -I$M/src/gallium/include
	-I$M/src/gallium/auxiliary -I$M/src/gallium/drivers -I$M/src/gallium/winsys
	-I$B/src -I$B/src/mesa -I$B/src/mapi"
python3 -I -c '
import json, shlex, sys
cc = json.load(open(sys.argv[1]))
e = [x for x in cc if x["file"].endswith("state_tracker/st_manager.c")][0]
print("\n".join(shlex.quote(a) for a in shlex.split(e["command"]) if a.startswith("-D")))
' "$B/compile_commands.json" > "$O/mesa-defines.rsp"
python3 -I "$H/gen-dispatch.py" "$H/ios-dispatch.txt" "$M/include" "$O/bridge.nm" "$O/dispatch.c"
for f in sweetgl sweet_panthor eagl layerdump sweetgl-pan-test "$O/dispatch"; do
	case $f in /*) src=$f.c ;; *) src=$H/$f.c ;; esac
	$CC -O2 -g -Wall -fvisibility=hidden -DSWEETGL_PANFROST @"$O/mesa-defines.rsp" $INC -I"$H" -c "$src" \
		-o "$O/$(basename "$f").o"
done
LIBS=$(cat "$O/static-libs.txt")
FW="-framework IOKit -framework CoreFoundation -framework IOSurface -framework OpenGLES -framework CoreGraphics -lobjc -lc++ -lz"
printf '_sweetgl_init\n_sweetgl_create\n_sweetgl_make_current\n_sweetgl_destroy\n_sweetgl_selftest\n' > "$O/exports.txt"
xcrun -sdk iphoneos clang++ -arch arm64 -miphoneos-version-min=16.0 -dynamiclib -dead_strip \
	-install_name /usr/lib/sweetgl.dylib -exported_symbols_list "$O/exports.txt" \
	-o "$O/sweetgl.dylib" "$O/sweetgl.o" "$O/sweet_panthor.o" "$O/eagl.o" "$O/layerdump.o" "$O/dispatch.o" \
	$LIBS $FW > "$O/link.log" 2>&1 || true
grep -v "warning: .*was built for newer" "$O/link.log" | head -100 || true
[ -f "$O/sweetgl.dylib" ] || { echo "sweetgl.dylib link failed"; exit 1; }
xcrun -sdk iphoneos clang++ -arch arm64 -miphoneos-version-min=16.0 -dead_strip \
	-o "$O/sweetgl-pan-test" "$O/sweetgl-pan-test.o" "$O/sweetgl.o" "$O/sweet_panthor.o" "$O/eagl.o" \
	"$O/layerdump.o" "$O/dispatch.o" $LIBS $FW > "$O/link-test.log" 2>&1 || true
grep -v "warning: .*was built for newer" "$O/link-test.log" | head -100 || true
[ -f "$O/sweetgl-pan-test" ] || { echo "sweetgl-pan-test link failed"; exit 1; }
codesign -f -s - "$O/sweetgl.dylib"
codesign -f -s - "$O/sweetgl-pan-test"
ls -l "$O/sweetgl.dylib" "$O/sweetgl-pan-test"
shasum -a 256 "$O/sweetgl.dylib" "$O/sweetgl-pan-test"
