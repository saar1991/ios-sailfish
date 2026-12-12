#!/bin/bash
# sweetmtl-dump for iOS 16 arm64: Metal's driver interface, read from the ObjC runtime.
set -euo pipefail
cd "$(dirname "$0")"
SDK=$(xcrun -sdk iphoneos --show-sdk-path)
CC="$(xcrun -sdk iphoneos -f clang)"
mkdir -p out
"$CC" -arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O1 -g -Wall -Wextra -Wno-unused-parameter \
	-fobjc-arc -o out/sweetmtl-dump dump.m -framework Foundation -framework Metal -framework QuartzCore
codesign -f -s - out/sweetmtl-dump
file out/sweetmtl-dump
shasum -a 256 out/sweetmtl-dump
