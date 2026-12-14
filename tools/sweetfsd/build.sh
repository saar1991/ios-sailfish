#!/bin/bash
# sweetfsd (the modem's file service, xnu 0341 /dev/sweetccci) and sweetat (its AT port, xnu 0344
# /dev/sweetat) for iOS 16 arm64.
set -euo pipefail
cd "$(dirname "$0")"
SDK=$(xcrun -sdk iphoneos --show-sdk-path)
CC="$(xcrun -sdk iphoneos -f clang)"
mkdir -p out
"$CC" -arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O2 -g -Wall -Wextra -Wno-unused-parameter \
	-o out/sweetfsd sweetfsd.c
"$CC" -arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O2 -g -Wall -Wextra -Wno-unused-parameter \
	-o out/sweetat sweetat.c
for b in sweetfsd sweetat; do
	codesign -f -s - --generate-entitlement-der --entitlements ent.plist out/$b
	codesign -dvvv --entitlements - out/$b 2>&1 | head -12
	file out/$b
	shasum -a 256 out/$b
done
