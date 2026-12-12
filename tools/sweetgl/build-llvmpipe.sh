#!/bin/bash
# wp210: build sweetgl.dylib with Mesa llvmpipe AND softpipe (CPU rendering)
# for iOS 16 arm64. Runs on an arm64 Mac with Xcode (GitHub Actions:
# .github/workflows/sweetgl-llvmpipe.yml).
#
#   MESA_SRC=path/to/mesa LLVM_IOS=path/to/llvm-ios tools/sweetgl/build-llvmpipe.sh
#       -> tools/sweetgl/out-lp/sweetgl.dylib
#
# Like build-sw.sh, plus -DSWEETGL_LLVMPIPE: llvmpipe by default, softpipe
# with SGLDRIVER=softpipe. LLVM_IOS is LLVM's static libraries built for
# iOS arm64, with a host llvm-config of the same configuration in its bin/
# (llvm-config reports paths relative to its own place).
#
# Too big for /usr/lib/sweetgl.dylib's space (17 MB): it goes into the
# software update ramdisk's (/usr/standalone/update/ramdisk/arm64SURamDisk.dmg,
# 108 MB in one extent), loaded from there by DYLD_INSERT_LIBRARIES.
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd)
M=${MESA_SRC:?set MESA_SRC to a Mesa source tree}
B=${MESA_BUILD:-$H/../../research/mesa-ios-lp}
L=${LLVM_IOS:?set LLVM_IOS to the iOS LLVM install}
O=$H/out-lp
# per-build shader cache directory (sweetgl.c sweetgl_cache_setup): the CI run, else a timestamp
BUILD_ID=${SWEETGL_BUILD_ID:-${GITHUB_RUN_ID:+run${GITHUB_RUN_ID}}}
BUILD_ID=${BUILD_ID:-local$(date +%s)}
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
llvm-config = '$L/bin/llvm-config'

[built-in options]
# UTIL_ARCH_*_ENDIAN: with -Dshader-cache=enabled the lexer's includes reach
# util/u_endian.h's <endian.h> branch, which only knows BYTE_ORDER and
# __BYTE_ORDER; the iOS SDK hides BYTE_ORDER under -std=c11 there (run
# 43949620268, program_lex.yy.c). Same values u_endian.h would pick.
# SWEETGL_CACHE_ID: llvmpipe's shader cache id when dladdr+stat of the dylib
# fails (the patch to lp_screen.c below).
c_args = ['-I$H/include', '-DUTIL_ARCH_LITTLE_ENDIAN=1', '-DUTIL_ARCH_BIG_ENDIAN=0', '-DSWEETGL_CACHE_ID="sweetgl-$BUILD_ID"']
cpp_args = ['-I$H/include', '-DUTIL_ARCH_LITTLE_ENDIAN=1', '-DUTIL_ARCH_BIG_ENDIAN=0', '-DSWEETGL_CACHE_ID="sweetgl-$BUILD_ID"']

[host_machine]
system = 'darwin'
subsystem = 'ios'
cpu_family = 'aarch64'
cpu = 'arm64'
endian = 'little'
CROSS

# llvmpipe makes its disk cache only if Mesa can name the dylib's mtime
# (dladdr + stat of lp_disk_cache_create and LLVMLinkInMCJIT); on the phone
# that failed ("disk shader cache off", log 2fbde5ff), so the cache was never
# made. Fall back to the build id (each build has its own cache directory
# anyway, sweetgl.c) and tell sweetgl.c that it did.
python3 - "$M/src/gallium/drivers/llvmpipe/lp_screen.c" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
if 'sweetgl_lp_cache_id_fallback' not in s:
    a = '''   if (!disk_cache_get_function_identifier(lp_disk_cache_create, &ctx) ||
       !disk_cache_get_function_identifier(LLVMLinkInMCJIT, &ctx))
      return;
'''
    assert s.count(a) == 1, 'lp_disk_cache_create changed'
    s = s.replace(a, '''   if (!disk_cache_get_function_identifier(lp_disk_cache_create, &ctx) ||
       !disk_cache_get_function_identifier(LLVMLinkInMCJIT, &ctx)) {
#ifdef SWEETGL_CACHE_ID
      /* sweetgl: no mtime for the dylib on iOS; the build id instead */
      _mesa_blake3_init(&ctx);
      _mesa_blake3_update(&ctx, SWEETGL_CACHE_ID, sizeof(SWEETGL_CACHE_ID));
      sweetgl_lp_cache_id_fallback = 1;
#else
      return;
#endif
   }
''')
    a = 'static void\nlp_disk_cache_create(struct llvmpipe_screen *screen)\n'
    assert s.count(a) == 1, 'lp_disk_cache_create signature changed'
    s = s.replace(a, 'int sweetgl_lp_cache_id_fallback;\n\n' + a)
    open(p, 'w').write(s)
    print('patched', p)
PY

# llvmpipe: no CPU wait on sampling an earlier scene's output, and the
# rasterizer profile printed by eagl.c (see lp-sweet.py)
python3 -I "$H/lp-sweet.py" "$M"

if [ ! -f "$B/build.ninja" ]; then
	(cd "$M" && meson setup "$B" --cross-file "$O/ios-cross.txt" \
		--buildtype=release -Db_ndebug=true -Ddefault_library=static \
		-Dplatforms= -Degl=disabled -Dglx=disabled -Dgbm=disabled \
		-Dgallium-drivers=softpipe,llvmpipe,panfrost -Dvulkan-drivers= \
		-Dllvm=enabled -Dshared-llvm=disabled -Dcpp_rtti=false -Ddraw-use-llvm=true \
		-Dgles1=disabled -Dgles2=enabled -Dopengl=true \
		-Dzstd=disabled -Dzlib=enabled -Dexpat=disabled -Dxmlconfig=disabled \
		-Dvalgrind=disabled -Dlibunwind=disabled -Dlmsensors=disabled \
		-Dbuild-tests=false -Dshader-cache=enabled -Dperfetto=false \
		-Dgallium-va=disabled -Dgallium-rusticl=false -Dtools= \
		-Dhtml-docs=disabled -Ddisplay-info=disabled -Dteflon=false)
fi

# every static library of the configuration (with panfrost: its per-arch libraries, genxml, kmod, libpan, ...)
python3 -I -c '
import json, os, subprocess, sys
t = json.loads(subprocess.check_output(["meson", "introspect", sys.argv[1], "--targets"]))
for x in t:
    if x["type"] == "static library":
        for f in x["filename"]:
            # the glsl/glcpp "standalone" libraries hold the offline compiler stubs of Mesa functions
            # (_mesa_program_state_flags returning 0, ...): never in the driver
            if "standalone" not in os.path.basename(f):
                print(os.path.relpath(f, sys.argv[1]))
' "$B" > "$O/static-libs.txt"
echo "$(wc -l < "$O/static-libs.txt") static libraries"
LIBS=$(tr '\n' ' ' < "$O/static-libs.txt")
set +e
(cd "$B" && ninja -k 0 $LIBS) > "$O/ninja.log" 2>&1
NINJA=$?
set -e
grep -E "error:|FAILED:|undefined|fatal" "$O/ninja.log" | head -400 > "$O/build-errors.txt" || true
echo "ninja exit $NINJA; $(grep -c 'FAILED:' "$O/ninja.log" || true) failed edges"
if [ "$NINJA" -ne 0 ]; then
	grep -B2 -A12 "FAILED:" "$O/ninja.log" | head -600 || true
	exit 1
fi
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
for f in sweetgl sweet_sw sweet_panthor eagl fastpath layerdump sweet_ssh sweetgl-pan-test "$O/dispatch"; do
	case $f in /*) src=$f.c ;; *) src=$H/$f.c ;; esac
	$CC -O2 -Wall -fvisibility=hidden -DSWEETGL_SOFTPIPE -DSWEETGL_LLVMPIPE -DSWEETGL_PANFROST -DSWEETGL_BUILD_ID="\"$BUILD_ID\"" @"$O/mesa-defines.rsp" $INC -I"$H" -c "$src" -o "$O/$(basename "$f").o"
done
printf '_sweetgl_init\n_sweetgl_create\n_sweetgl_make_current\n_sweetgl_destroy\n_sweetgl_selftest\n' > "$O/exports.txt"
xcrun -sdk iphoneos clang++ -arch arm64 -miphoneos-version-min=16.0 -dynamiclib -dead_strip \
	-install_name /usr/lib/sweetgl.dylib -exported_symbols_list "$O/exports.txt" \
	-o "$O/sweetgl.dylib" "$O/sweetgl.o" "$O/sweet_sw.o" "$O/sweet_panthor.o" "$O/eagl.o" "$O/fastpath.o" "$O/layerdump.o" "$O/sweet_ssh.o" "$O/dispatch.o" \
	$(for l in $LIBS; do echo "$B/$l"; done) \
	"$L"/lib/libLLVM*.a \
	-framework IOKit -framework CoreFoundation -framework IOSurface -framework OpenGLES -framework CoreGraphics -lobjc -lc++ -lz \
	> "$O/link.log" 2>&1 || { cat "$O/link.log"; exit 1; }
grep -v "static initializer\|was built for newer" "$O/link.log" || true
# two definitions of one function: the linker keeps one of them, maybe the wrong one
if grep -q "duplicate symbol" "$O/link.log"; then
	echo "duplicate symbols in the dylib link"
	exit 1
fi
# the GPU test program (SGLDRIVER=panfrost unless set; "SGLDRIVER=llvmpipe sweetgl-pan-test -" checks llvmpipe)
xcrun -sdk iphoneos clang++ -arch arm64 -miphoneos-version-min=16.0 -dead_strip \
	-o "$O/sweetgl-pan-test" "$O/sweetgl-pan-test.o" "$O/sweetgl.o" "$O/sweet_sw.o" "$O/sweet_panthor.o" "$O/eagl.o" \
	"$O/fastpath.o" "$O/layerdump.o" "$O/dispatch.o" \
	$(for l in $LIBS; do echo "$B/$l"; done) \
	"$L"/lib/libLLVM*.a \
	-framework IOKit -framework CoreFoundation -framework IOSurface -framework OpenGLES -framework CoreGraphics -lobjc -lc++ -lz
xcrun -sdk iphoneos strip -x "$O/sweetgl-pan-test"
codesign -f -s - "$O/sweetgl-pan-test"
# The installed file must fit the ramdisk's 113246235 bytes: drop the local
# symbols, keep a copy with them for reading profiles.
cp "$O/sweetgl.dylib" "$O/sweetgl.unstripped.dylib"
xcrun -sdk iphoneos strip -x "$O/sweetgl.dylib"
codesign -f -s - "$O/sweetgl.dylib"
ls -l "$O/sweetgl.dylib"
ls -l "$O/sweetgl-pan-test"
shasum -a 256 "$O/sweetgl.dylib" "$O/sweetgl-pan-test"

# SweetMetal (tools/sweetmtl): the Metal driver for the Mali-G610 on the same Mesa (panfrost, LLVM for the
# AIR -> NIR translation), loaded by Metal.framework into apps from /var/mobile/gpu/SweetMetal.bundle; and
# sweetmtl-test (frames checked pixel by pixel, every VectorKit function translated and compiled)
S=$H/../sweetmtl
SO=$O/sweetmtl
mkdir -p "$SO"
for f in sweetmtl_air sweetmtl_pipe; do
	$CC -O2 -Wall -fvisibility=hidden @"$O/mesa-defines.rsp" $INC -I"$B/src/compiler/nir" -I"$M/src/compiler/nir" \
		-I"$B/src/compiler" -I"$M/src/compiler" -I"$L/include" -I"$S" -c "$S/$f.c" -o "$SO/$f.o"
done
OBJC=(-O1 -g -Wall -Wextra -Wno-unused-parameter -fobjc-arc -fvisibility=hidden
	-Wno-protocol -Wno-objc-protocol-property-synthesis -Wno-deprecated-declarations -Wno-mismatched-parameter-types
	-Wno-mismatched-return-types -Wno-incompatible-pointer-types -Wno-objc-property-implementation
	-Wno-objc-protocol-method-implementation -Wno-property-attribute-mismatch -Wno-missing-field-initializers)
for f in base device resources library commands; do
	$CC "${OBJC[@]}" -I"$S" -c "$S/$f.m" -o "$SO/$f.o"
done
rm -rf "$O/SweetMetal.bundle"
mkdir -p "$O/SweetMetal.bundle"
cp "$S/Info.plist" "$O/SweetMetal.bundle/Info.plist"
# _MTLDevice (the principal's superclass) is Metal's; -U lets dyld find it in Metal at load time
xcrun -sdk iphoneos clang++ -arch arm64 -miphoneos-version-min=16.0 -bundle -dead_strip -fobjc-arc \
	-o "$O/SweetMetal.bundle/SweetMetal" "$SO"/base.o "$SO"/device.o "$SO"/resources.o "$SO"/library.o "$SO"/commands.o \
	"$SO"/sweetmtl_air.o "$SO"/sweetmtl_pipe.o "$O/sweet_panthor.o" \
	$(for l in $LIBS; do echo "$B/$l"; done) \
	"$L"/lib/libLLVM*.a \
	-framework Foundation -framework Metal -framework QuartzCore -framework IOSurface -framework IOKit \
	-framework CoreFoundation -lobjc -lc++ -lz \
	'-Wl,-U,_OBJC_CLASS_$__MTLDevice' '-Wl,-U,_OBJC_METACLASS_$__MTLDevice' \
	> "$O/sweetmtl-link.log" 2>&1 || { cat "$O/sweetmtl-link.log"; exit 1; }
grep -v "static initializer\|was built for newer" "$O/sweetmtl-link.log" || true
if grep -q "duplicate symbol" "$O/sweetmtl-link.log"; then
	echo "duplicate symbols in the SweetMetal link"
	exit 1
fi
xcrun -sdk iphoneos strip -x "$O/SweetMetal.bundle/SweetMetal"
codesign -f -s - "$O/SweetMetal.bundle"
$CC "${OBJC[@]}" -o "$O/sweetmtl-test" "$S/test.m" -framework Foundation -framework Metal -framework IOKit -framework IOSurface
codesign -f -s - "$O/sweetmtl-test"
ls -l "$O/SweetMetal.bundle/SweetMetal" "$O/sweetmtl-test"
shasum -a 256 "$O/SweetMetal.bundle/SweetMetal" "$O/sweetmtl-test"
