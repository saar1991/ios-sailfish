#!/bin/bash
# sweetfsd for iOS 16 arm64: the modem's file service (xnu 0341 /dev/sweetccci).
set -euo pipefail
cd "$(dirname "$0")"
SDK=$(xcrun -sdk iphoneos --show-sdk-path)
CC="$(xcrun -sdk iphoneos -f clang)"
mkdir -p out
"$CC" -arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O2 -g -Wall -Wextra -Wno-unused-parameter \
	-o out/sweetfsd sweetfsd.c
codesign -f -s - --generate-entitlement-der --entitlements ent.plist out/sweetfsd
codesign -dvvv --entitlements - out/sweetfsd 2>&1 | head -30
file out/sweetfsd
shasum -a 256 out/sweetfsd
