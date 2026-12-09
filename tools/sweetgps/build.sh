#!/bin/bash
# sweetgps for iOS 16 arm64 (plain arm64, not arm64e: libmnl calls our function pointers unsigned).
set -euo pipefail
cd "$(dirname "$0")"
SDK=$(xcrun -sdk iphoneos --show-sdk-path)
CC="$(xcrun -sdk iphoneos -f clang)"
mkdir -p out
"$CC" -arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O2 -g -Wall -Wextra -Wno-unused-parameter \
	-Wno-deprecated-declarations \
	-o out/sweetgps main.c bionic.c elfload.c agps.c lvarargs.S -framework CoreFoundation -framework CFNetwork
cp out/sweetgps out/sweetgps.unsigned
codesign -f -s - --entitlements ent.plist out/sweetgps
codesign -dvvv --entitlements - out/sweetgps 2>&1 | head -20
file out/sweetgps
shasum -a 256 out/sweetgps
