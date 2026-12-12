/*
 * sweetmtl-test: asks Metal for a device (SweetMetal is the only one) and runs a small frame:
 * a library, a pipeline from its first vertex + fragment functions, a render pass into a texture
 * cleared to red, one draw, commit, wait. Stage 1 draws nothing; this checks the plumbing.
 *   sweetmtl-test [path.metallib]
 */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <stdio.h>

@interface NSObject (SweetMTLPrincipal)
- (id)initWithAcceleratorPort:(unsigned int)port;
@end

int
main(int argc, char **argv)
{
	@autoreleasepool {
		id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
		printf("device: %s (%s)\n", dev ? dev.name.UTF8String : "none", dev ? object_getClassName(dev) : "-");
		if (dev == nil) {
			/* without kernel 0333 Metal knows no plugin: load the bundle the way Metal would */
			NSBundle *b = [NSBundle bundleWithPath:@"/System/Library/Extensions/../../../private/var/mobile/gpu/SweetMetal.bundle"];
			Class c = [b classNamed:@"SweetMTLPrincipal"];
			printf("Metal found no device; bundle %s, class %s: loading it directly (is kernel 0333 running?)\n",
			       b ? "found" : "NOT found", c ? "found" : "NOT found");
			if (c != Nil) {
				dev = [(id)[c alloc] initWithAcceleratorPort:0];
				printf("device: %s (%s)\n", dev ? dev.name.UTF8String : "none", dev ? object_getClassName(dev) : "-");
			}
		}
		if (dev == nil) {
			return 1;
		}
		printf("registryID %#llx, Apple4 %d, Apple5 %d, maxThreads %lu\n", dev.registryID, [dev supportsFamily:MTLGPUFamilyApple4],
		       [dev supportsFamily:MTLGPUFamilyApple5], (unsigned long)dev.maxThreadsPerThreadgroup.width);
		id<MTLCommandQueue> q = [dev newCommandQueue];
		NSString *path = argc > 1 ? @(argv[1]) : @"/System/Library/PrivateFrameworks/VectorKit.framework/default.metallib";
		NSError *e = nil;
		id<MTLLibrary> lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:path] error:&e];
		printf("library %s: %lu functions %s\n", path.UTF8String, (unsigned long)lib.functionNames.count,
		       e ? e.description.UTF8String : "");
		id<MTLFunction> vf = nil, ff = nil;
		for (NSString *n in lib.functionNames) {
			id<MTLFunction> f = [lib newFunctionWithName:n];
			if (vf == nil && f.functionType == MTLFunctionTypeVertex) {
				vf = f;
			} else if (ff == nil && f.functionType == MTLFunctionTypeFragment) {
				ff = f;
			}
		}
		printf("functions %s / %s\n", vf ? vf.name.UTF8String : "-", ff ? ff.name.UTF8String : "-");
		id<MTLBuffer> buf = [dev newBufferWithLength:4096 options:MTLResourceStorageModeShared];
		memset(buf.contents, 0x5a, 4096);
		MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:64 height:64
											mipmapped:NO];
		td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
		id<MTLTexture> tex = [dev newTextureWithDescriptor:td];
		MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
		pd.vertexFunction = vf;
		pd.fragmentFunction = ff;
		pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
		id<MTLRenderPipelineState> ps = [dev newRenderPipelineStateWithDescriptor:pd error:&e];
		id<MTLCommandBuffer> cb = [q commandBuffer];
		MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
		rp.colorAttachments[0].texture = tex;
		rp.colorAttachments[0].loadAction = MTLLoadActionClear;
		rp.colorAttachments[0].storeAction = MTLStoreActionStore;
		rp.colorAttachments[0].clearColor = MTLClearColorMake(1, 0, 0, 1);
		id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
		[enc setRenderPipelineState:ps];
		[enc setVertexBuffer:buf offset:0 atIndex:0];
		[enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[enc endEncoding];
		__block int completed = 0;
		[cb addCompletedHandler:^(id<MTLCommandBuffer> c) {
			completed = 1;
		}];
		[cb commit];
		[cb waitUntilCompleted];
		uint32_t px = 0;
		[tex getBytes:&px bytesPerRow:256 fromRegion:MTLRegionMake2D(32, 32, 1, 1) mipmapLevel:0];
		printf("command buffer status %lu, completed handler %d, pixel %08x (stage 1 draws nothing: 0)\n", (unsigned long)cb.status,
		       completed, px);
		/* a method SweetMetal lacks: must be logged as MISSING and answer nil, not crash */
		id h = [(id)dev newHeapWithDescriptor:[MTLHeapDescriptor new]];
		printf("newHeapWithDescriptor -> %p (expected nil, logged as MISSING)\n", (__bridge void *)h);
	}
	return 0;
}
