#!/bin/sh
# Metal survey (2026-12-12), read-only: what iOS 16's Metal needs from a GPU driver, and what
# Maps' map renderer (VectorKit) needs from Metal. Saves the code of Metal.framework, IOGPU,
# the iPhone 8 driver AGXMetalA11, MTLCompiler, MetalKit and IOAccelerator (dyld cache
# pieces), the shader libraries (*.metallib) of VectorKit and Maps, and the driver bundles'
# file lists and Info.plists. Changes nothing. Result: /var/mobile/metal-survey (done at the end).
O=/var/mobile/metal-survey
C=/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64
rm -rf $O
mkdir -p $O/cache $O/metallib $O/plist
# name, sub-cache, first 4 KiB block, blocks (from the cache header's image list)
while read n s b c; do
	dd if=$C.$s of=$O/cache/$n.bin bs=4096 skip=$b count=$c >> $O/err.txt 2>&1
done <<EOF
Metal 01 6584 448
IOGPU 31 404 52
AGXMetalA11 39 8930 447
MTLCompiler 17 21521 149
MetalKit 29 7156 27
IOAccelerator 15 13427 6
MTLCompilerHelper 29 18067 2
EOF
ls -la $C* > $O/cache-ls.txt 2>&1
# every shader library on the system (names and sizes only)
find /System/Library /Applications /usr -xdev -name '*.metallib' -exec ls -l {} \; > $O/metallibs.txt 2>> $O/err.txt
# VectorKit's and Maps' shader libraries themselves
for d in /System/Library/PrivateFrameworks/VectorKit.framework /Applications/Maps.app; do
	ls -laR $d > $O/ls-$(basename $d).txt 2>&1
	find $d -name '*.metallib' | while read f; do
		cp "$f" "$O/metallib/$(basename $d)-$(echo "${f#$d/}" | tr / _)"
	done
done
# driver bundles and frameworks: file lists and Info.plists
ls -la /System/Library/Extensions > $O/ls-Extensions.txt 2>&1
for d in /System/Library/Extensions/AGXMetalA11.bundle /System/Library/Extensions/AppleMetalGLRenderer.bundle \
	/System/Library/Frameworks/Metal.framework /System/Library/Frameworks/MetalKit.framework \
	/System/Library/PrivateFrameworks/MTLCompiler.framework /System/Library/PrivateFrameworks/IOGPU.framework \
	/System/Library/PrivateFrameworks/GPUCompiler.framework /System/Library/PrivateFrameworks/AGXCompilerCore.framework; do
	ls -laR $d > $O/ls-$(basename $d).txt 2>&1
	find $d -name 'Info.plist' | while read f; do
		cp "$f" "$O/plist/$(basename $d)-$(echo "${f#$d/}" | tr / _)"
	done
done
date > $O/done
du -sk $O
