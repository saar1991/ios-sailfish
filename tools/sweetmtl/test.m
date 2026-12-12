/*
 * sweetmtl-test: asks Metal for a device (SweetMetal is the only one) and runs a small frame:
 * a library, a pipeline from its first vertex + fragment functions, a render pass into a texture
 * cleared to red, one draw, commit, wait. Stage 1 draws nothing; this checks the plumbing.
 *   sweetmtl-test [path.metallib]
 */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#import <IOKit/IOKitLib.h>
#include <stdio.h>

@interface NSObject (SweetMTLPrincipal)
- (id)initWithAcceleratorPort:(unsigned int)port;
@end

/*
 * Look inside Metal.framework (iOS 16.7.x, build 20H392, this phone's dyld cache): addresses are the
 * unslid ones from the cache (Metal's __TEXT at 0x181a14000), the slide comes from where Metal is
 * loaded now. MTLRegisterDevices 0x181b144c8, its plugin loader 0x181a3c7c8 (returns the plugin class
 * or nil), the check the loader makes: [class <stub 0x181bca9a0>: [<classref 0x1dcdc0f70> class]].
 */
#include <dlfcn.h>
static const char *
stub_sel(uintptr_t stub)
{
	/* objc stub: adrp x1, selref@PAGE; ldr x1, [x1, selref@PAGEOFF]; ... */
	uint32_t a = ((uint32_t *)stub)[0], l = ((uint32_t *)stub)[1];
	if ((a & 0x9f00001f) != 0x90000001 || (l & 0xffc003ff) != 0xf9400021) {
		return "(not an objc stub)";
	}
	int64_t imm = ((a >> 29) & 3) | (((a >> 5) & 0x7ffff) << 2);
	if (imm & (1 << 20)) {
		imm -= 1 << 21;
	}
	uintptr_t selref = (stub & ~(uintptr_t)0xfff) + (imm << 12) + ((l >> 10) & 0xfff) * 8;
	return sel_getName(*(SEL *)selref);
}

static void
metal_internals(void)
{
	Dl_info di = {0};
	if (!dladdr((const void *)MTLCreateSystemDefaultDevice, &di) || di.dli_fbase == NULL) {
		printf("Metal: dladdr failed\n");
		return;
	}
	intptr_t slide = (intptr_t)di.dli_fbase - 0x181a14000;
	printf("Metal at %p (slide %#lx), %s\n", di.dli_fbase, (long)slide, di.dli_fname);
	uintptr_t stubs[] = {0x181bca9a0, 0x181bc92e0, 0x181bd15c0, 0x181bd15e0, 0x181bc47e0, 0x181bc48e0, 0x181bcd6a0, 0x181bc4fa0,
			     0x181bc9200, 0x181bc9180, 0x181bc3e00};
	for (size_t i = 0; i < sizeof(stubs) / sizeof(stubs[0]); i++) {
		printf("  stub %#lx: %s\n", (unsigned long)stubs[i], stub_sel(stubs[i] + slide));
	}
	Class cr = *(Class __unsafe_unretained *)(0x1dcdc0f70 + slide);
	printf("  the loader's check: [class %s %s]\n", stub_sel(0x181bca9a0 + slide), cr ? class_getName(cr) : "nil");
	void *arr = *(void **)(0x1e1d86730 + slide);
	printf("  device array %p (%s), once token %ld\n", arr, arr ? [[(__bridge id)arr description] UTF8String] : "-",
	       *(long *)(0x1e1d86738 + slide));
	Class (*loader)(io_service_t) = (Class(*)(io_service_t))(0x181a3c7c8 + slide);
	io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOAcceleratorES"));
	Class c = s ? loader(s) : Nil;
	printf("  plugin loader(service %#x) -> %s\n", s, c ? class_getName(c) : "nil");
	if (s) IOObjectRelease(s);
	void (*reg)(void) = (void (*)(void))(0x181b144c8 + slide);
	reg();
	arr = *(void **)(0x1e1d86730 + slide);
	printf("  after calling MTLRegisterDevices again: device array %s\n", arr ? [[(__bridge id)arr description] UTF8String] : "-");
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
		printf("device: %s (%s)\n", dev ? dev.name.UTF8String : "none", dev ? object_getClassName(dev) : "-");
		if (dev == nil) {
			/* retrace Metal's MTLRegisterDevices step by step, to see where it stops */
			io_iterator_t it = 0;
			kern_return_t kr = IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOAcceleratorES"), &it);
			printf("IOAcceleratorES lookup: kr %#x\n", kr);
			for (io_service_t s; kr == KERN_SUCCESS && (s = IOIteratorNext(it)) != 0; IOObjectRelease(s)) {
				io_name_t cls = "", nm = "";
				IOObjectGetClass(s, cls);
				IORegistryEntryGetName(s, nm);
				CFTypeRef pn = IORegistryEntryCreateCFProperty(s, CFSTR("MetalPluginName"), kCFAllocatorDefault, 0);
				CFTypeRef pc = IORegistryEntryCreateCFProperty(s, CFSTR("MetalPluginClassName"), kCFAllocatorDefault, 0);
				printf("  service %#x class %s name %s: MetalPluginName %s, MetalPluginClassName %s\n", s, cls, nm,
				       pn ? [[(__bridge id)pn description] UTF8String] : "(none)", pc ? [[(__bridge id)pc description] UTF8String] : "(none)");
				if (pn != NULL && CFGetTypeID(pn) == CFStringGetTypeID()) {
					NSString *path = [[@"/System/Library/Extensions" stringByAppendingPathComponent:(__bridge NSString *)pn]
					    stringByAppendingString:@".bundle"];
					NSBundle *b = [NSBundle bundleWithPath:path];
					Class c = pc ? [b classNamed:(__bridge NSString *)pc] : Nil;
					printf("  bundle %s: %s; class %s; NSObject subclass %d; loaded %d\n", path.UTF8String, b ? "found" : "NOT found",
					       c ? class_getName(c) : "NOT found", c ? [c isSubclassOfClass:NSObject.class] : 0, b.isLoaded);
				}
				if (pn) CFRelease(pn);
				if (pc) CFRelease(pc);
			}
			if (it) IOObjectRelease(it);
			metal_internals();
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
