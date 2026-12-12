#!/bin/bash
# sweetmtl for iOS 16 arm64:
#   out/sweetmtl-dump          Metal's driver interface, read from the ObjC runtime
#   out/SweetMetal.bundle      the Metal driver (stage 1: recording, draws nothing), for /var/mobile/gpu
#   out/sweetmtl-test          asks Metal for a device and runs a small frame
set -euo pipefail
cd "$(dirname "$0")"
SDK=$(xcrun -sdk iphoneos --show-sdk-path)
CC="$(xcrun -sdk iphoneos -f clang)"
FLAGS=(-arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O1 -g -Wall -Wextra -Wno-unused-parameter -fobjc-arc
	-Wno-protocol -Wno-objc-protocol-property-synthesis -Wno-deprecated-declarations -Wno-mismatched-parameter-types
	-Wno-mismatched-return-types -Wno-incompatible-pointer-types -Wno-objc-property-implementation
	-Wno-objc-protocol-method-implementation -Wno-property-attribute-mismatch -Wno-missing-field-initializers)
FW=(-framework Foundation -framework Metal -framework QuartzCore -framework IOSurface -framework IOKit)
mkdir -p out
rm -rf out/SweetMetal.bundle
"$CC" "${FLAGS[@]}" -o out/sweetmtl-dump dump.m "${FW[@]}"
codesign -f -s - out/sweetmtl-dump
SRC=(base.m device.m resources.m library.m commands.m)
mkdir -p out/SweetMetal.bundle
cp Info.plist out/SweetMetal.bundle/Info.plist
# _MTLDevice (the principal's superclass) is Metal's; -U lets dyld find it in Metal at load time
"$CC" "${FLAGS[@]}" -bundle -o out/SweetMetal.bundle/SweetMetal "${SRC[@]}" "${FW[@]}" \
	'-Wl,-U,_OBJC_CLASS_$__MTLDevice' '-Wl,-U,_OBJC_METACLASS_$__MTLDevice' 2>&1 | tee out/bundle-build.log
test -f out/SweetMetal.bundle/SweetMetal
grep -c '_MTLDevice' "$SDK/System/Library/Frameworks/Metal.framework/Metal.tbd" || echo "(_MTLDevice is not in the SDK's Metal.tbd)"
nm -m out/SweetMetal.bundle/SweetMetal | grep -i '_MTLDevice' || true
codesign -f -s - out/SweetMetal.bundle
# the test tool gets the device through Metal like any app (Metal loads the bundle)
"$CC" "${FLAGS[@]}" -o out/sweetmtl-test test.m "${FW[@]}"
codesign -f -s - out/sweetmtl-test
file out/sweetmtl-dump out/SweetMetal.bundle/SweetMetal out/sweetmtl-test
shasum -a 256 out/SweetMetal.bundle/SweetMetal out/sweetmtl-test
ls -la out/SweetMetal.bundle
