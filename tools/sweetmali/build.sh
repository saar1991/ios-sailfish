#!/bin/bash
# sweetmali-test for iOS 16 arm64: the SweetMali service (xnu 0322) from user space.
set -euo pipefail
cd "$(dirname "$0")"
SDK=$(xcrun -sdk iphoneos --show-sdk-path)
CC="$(xcrun -sdk iphoneos -f clang)"
mkdir -p out
"$CC" -arch arm64 -isysroot "$SDK" -miphoneos-version-min=16.0 -O2 -g -Wall -Wextra -Wno-unused-parameter \
	-o out/sweetmali-test sweetmali-test.c -framework IOKit
codesign -f -s - out/sweetmali-test
file out/sweetmali-test
shasum -a 256 out/sweetmali-test
