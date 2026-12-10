#!/bin/bash
# sweetgps for iOS 16 arm64 (plain arm64, not arm64e: libmnl calls our function pointers unsigned).
set -euo pipefail
cd "$(dirname "$0")"
SDK=$(xcrun -sdk iphoneos --show-sdk-path)
CC="$(xcrun -sdk iphoneos -f clang)"
mkdir -p out
"$CC" -arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O2 -g -Wall -Wextra -Wno-unused-parameter \
	-Wno-deprecated-declarations \
	-c -fobjc-arc -o out/loc.o loc.m
"$CC" -arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O2 -g -Wall -Wextra -Wno-unused-parameter \
	-Wno-deprecated-declarations \
	-c -fobjc-arc -o out/oslog.o oslog.m
"$CC" -arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O2 -g -Wall -Wextra -Wno-unused-parameter \
	-Wno-deprecated-declarations \
	-c -fobjc-arc -o out/mg.o mg.m
"$CC" -arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O2 -g -Wall -Wextra -Wno-unused-parameter \
	-Wno-deprecated-declarations \
	-c -fobjc-arc -o out/tech.o tech.m
"$CC" -arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O2 -g -Wall -Wextra -Wno-unused-parameter \
	-Wno-deprecated-declarations \
	-c -fobjc-arc -o out/serve.o serve.m
"$CC" -arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O2 -g -Wall -Wextra -Wno-unused-parameter \
	-Wno-deprecated-declarations \
	-o out/sweetgps main.c bionic.c elfload.c agps.c pref.c lvarargs.S out/loc.o out/oslog.o out/mg.o out/tech.o out/serve.o -framework CoreFoundation -framework CFNetwork \
	-framework Foundation -framework CoreLocation -framework Security -framework IOKit
cp out/sweetgps out/sweetgps.unsigned
codesign -f -s - --generate-entitlement-der --entitlements ent.plist out/sweetgps
codesign -dvvv --entitlements - out/sweetgps 2>&1 | head -40
python3 -c "import struct,sys
d=open('out/sweetgps','rb').read()
m=d.rfind(b'\\xfa\\xde\\x0c\\xc0')
n=struct.unpack('>I',d[m+8:m+12])[0]
print('signature blobs:',[hex(struct.unpack('>I',d[m+12+8*i:m+16+8*i])[0]) for i in range(n)])"
file out/sweetgps
shasum -a 256 out/sweetgps
