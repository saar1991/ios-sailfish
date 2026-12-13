/*
 * sweetmtl-test: asks Metal for a device (SweetMetal is the only one) and checks it.
 *   sweetmtl-test              frames with VectorKit's own Clear shaders (Alloy library): a triangle over a
 *                              cleared texture, read back and checked pixel by pixel; then the same through
 *                              4x MSAA + resolve + depth (Maps' setup) and into an IOSurface (a drawable)
 *   sweetmtl-test stress render|alloc [frames]
 *                              Maps-like frames into a 750x1334 IOSurface (4x MSAA resolve, D32F_S8 depth/stencil,
 *                              200 draws, three frames in flight); "alloc" also makes new buffers every frame and
 *                              new render targets every 20 frames while earlier frames still run
 *   sweetmtl-test translate [lib.metallib ...]
 *                              every function of the libraries (default: VectorKit's two) translated and
 *                              compiled for the Mali; SWEETMTL_NOCOMPILE=1 translates only,
 *                              SWEETMTL_NIR_DIR=dir writes each function's NIR there
 */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#import <IOKit/IOKitLib.h>
#import <IOSurface/IOSurfaceRef.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

@interface NSObject (SweetMTLPrincipal)
- (id)initWithAcceleratorPort:(unsigned int)port;
- (NSString *)sweetTranslateFunction:(id)f compile:(BOOL)compile summary:(NSString **)summary;
@end

#define VK "/System/Library/PrivateFrameworks/VectorKit.framework/"
#define ALLOY VK "metal_libraries/AlloyCommonLibrary.metallib"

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
	Class cr = (__bridge Class)(*(void **)(0x1dcdc0f70 + slide));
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

static id<MTLDevice>
get_device(void)
{
	id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
	printf("device: %s (%s)\n", dev ? dev.name.UTF8String : "none", dev ? object_getClassName(dev) : "-");
	if (dev != nil) {
		return dev;
	}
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
		if (pn) CFRelease(pn);
		if (pc) CFRelease(pc);
	}
	if (it) IOObjectRelease(it);
	metal_internals();
	/* without kernel 0333 Metal knows no plugin: load the bundle the way Metal would */
	NSBundle *b = [NSBundle bundleWithPath:@"/System/Library/Extensions/../../../private/var/mobile/gpu/SweetMetal.bundle"];
	Class c = [b classNamed:@"SweetMTLPrincipal"];
	printf("Metal found no device; bundle %s, class %s: loading it directly (is kernel 0333 running?)\n", b ? "found" : "NOT found",
	       c ? "found" : "NOT found");
	if (c != Nil) {
		dev = [(id)[c alloc] initWithAcceleratorPort:0];
		printf("device: %s (%s)\n", dev ? dev.name.UTF8String : "none", dev ? object_getClassName(dev) : "-");
	}
	return dev;
}

static double
now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

/* every function of the libraries through the translator (and the Mali compiler) */
static int
translate_all(id<MTLDevice> dev, int argc, char **argv)
{
	NSMutableArray *libs = [NSMutableArray array];
	for (int i = 2; i < argc; i++) {
		[libs addObject:@(argv[i])];
	}
	if (libs.count == 0) {
		[libs addObjectsFromArray:@[ @ALLOY, @VK "default.metallib" ]];
	}
	BOOL compile = !(getenv("SWEETMTL_NOCOMPILE") && getenv("SWEETMTL_NOCOMPILE")[0] == '1');
	if (![(id)dev respondsToSelector:@selector(sweetTranslateFunction:compile:summary:)]) {
		printf("not a SweetMetal device\n");
		return 1;
	}
	unsigned ok = 0, bad = 0;
	double total = 0;
	for (NSString *path in libs) {
		NSError *e = nil;
		id<MTLLibrary> lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:path] error:&e];
		printf("== %s: %lu functions %s\n", path.UTF8String, (unsigned long)lib.functionNames.count, e ? e.description.UTF8String : "");
		for (NSString *n in lib.functionNames) {
			@autoreleasepool {
				id<MTLFunction> f = [lib newFunctionWithName:n];
				/* the name first: if the compiler crashes, the last line names the function */
				printf("%-60s ", n.UTF8String);
				fflush(stdout);
				NSString *summary = nil;
				double t0 = now_ms();
				NSString *err = [(id)dev sweetTranslateFunction:f compile:compile summary:&summary];
				total += now_ms() - t0;
				if (err == nil) {
					ok++;
					printf("ok   %s\n", summary.UTF8String);
				} else {
					bad++;
					printf("FAIL %s\n", err.UTF8String);
				}
				fflush(stdout);
			}
		}
	}
	printf("translate%s: %u ok, %u failed, %.0f ms in all\n", compile ? " + compile" : "", ok, bad, total);
	return bad ? 2 : 0;
}

struct clear_constants {
	float color[4];
	float depth;
	float pad[3];
};

static uint32_t
px(const uint32_t *img, unsigned pitch_px, unsigned x, unsigned y)
{
	return img[y * pitch_px + x];
}

/*
 * One frame with Alloy's Clear shaders: target cleared to red, a green triangle over its lower left half
 * (NDC (-1,-1) (1,-1) (-1,1)). (40,56) must be green and (40,8) red: also checks that y points up in NDC.
 */
static int
check_image(const char *what, const uint32_t *img, unsigned w, unsigned h, unsigned pitch_px, uint32_t inside, uint32_t outside)
{
	unsigned xi = w * 40 / 64, yi = h * 56 / 64, yo = h * 8 / 64;
	uint32_t a = px(img, pitch_px, xi, yi), b = px(img, pitch_px, xi, yo);
	unsigned n_in = 0, n_out = 0, n_other = 0;
	for (unsigned y = 0; y < h; y++) {
		for (unsigned x = 0; x < w; x++) {
			uint32_t v = px(img, pitch_px, x, y);
			n_in += v == inside;
			n_out += v == outside;
			n_other += v != inside && v != outside;
		}
	}
	int good = a == inside && b == outside && n_in > w * h * 45 / 100 && n_in < w * h * 55 / 100;
	printf("%s: pixel (%u,%u) %08x (want %08x), (%u,%u) %08x (want %08x); %u triangle, %u clear, %u other pixels: %s\n", what, xi, yi,
	       a, inside, xi, yo, b, outside, n_in, n_out, n_other, good ? "GOOD" : "WRONG");
	return good;
}

static id<MTLRenderPipelineState>
clear_pipeline(id<MTLDevice> dev, id<MTLLibrary> lib, NSUInteger samples, BOOL depth)
{
	MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
	pd.vertexFunction = [lib newFunctionWithName:@"Clear::clear_vertex"];
	pd.fragmentFunction = [lib newFunctionWithName:@"Clear::clear_fragment"];
	pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
	if (depth) {
		pd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
		pd.stencilAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
	}
	pd.rasterSampleCount = samples;
	MTLVertexDescriptor *vd = [MTLVertexDescriptor vertexDescriptor];
	vd.attributes[0].format = MTLVertexFormatFloat2;
	vd.attributes[0].offset = 0;
	vd.attributes[0].bufferIndex = 0;
	vd.layouts[0].stride = 8;
	pd.vertexDescriptor = vd;
	NSError *e = nil;
	id<MTLRenderPipelineState> ps = [dev newRenderPipelineStateWithDescriptor:pd error:&e];
	if (ps == nil) {
		printf("pipeline: %s\n", e.description.UTF8String);
	}
	return ps;
}

static void
encode_triangle(id<MTLRenderCommandEncoder> enc, id<MTLRenderPipelineState> ps, id<MTLBuffer> verts, id<MTLBuffer> fconst,
		const struct clear_constants *k)
{
	[enc setRenderPipelineState:ps];
	[enc setVertexBuffer:verts offset:0 atIndex:0];
	[enc setVertexBytes:k length:sizeof(*k) atIndex:1];
	[enc setFragmentBuffer:fconst offset:0 atIndex:0];
	[enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
}

/*
 * Textures uploaded the way Maps starts (sweetlog-g2: two R8 128x128 with 8 levels, level by level; also
 * B5G6R5 256x256, RG8 256x352, RGBA32F 64x1), then the second R8 one sampled with Alloy's TextureRect shaders
 * over a 64x64 target: the texture's top left quadrant is 255, so the target's top left quadrant must be red,
 * the rest black.
 */
static int
texture_frame(id<MTLDevice> dev, id<MTLCommandQueue> q, id<MTLLibrary> lib, id<MTLTexture> target)
{
	double t0 = now_ms();
	id<MTLTexture> r8[2];
	unsigned uploads = 0;
	for (int k = 0; k < 2; k++) {
		MTLTextureDescriptor *rd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm width:128
											     height:128
											  mipmapped:YES];
		rd.usage = MTLTextureUsageShaderRead;
		r8[k] = [dev newTextureWithDescriptor:rd];
		for (NSUInteger l = 0; l < r8[k].mipmapLevelCount; l++) {
			NSUInteger n = MAX(128u >> l, 1u);
			uint8_t *p = malloc(n * n);
			for (NSUInteger y = 0; y < n; y++) {
				for (NSUInteger x = 0; x < n; x++) {
					p[y * n + x] = (x < n / 2 && y < n / 2) ? 255 : 0;
				}
			}
			[r8[k] replaceRegion:MTLRegionMake2D(0, 0, n, n) mipmapLevel:l slice:0 withBytes:p bytesPerRow:n bytesPerImage:n * n];
			free(p);
			uploads++;
		}
	}
	struct {
		MTLPixelFormat f;
		unsigned w, h, bpp;
	} more[] = {{MTLPixelFormatB5G6R5Unorm, 256, 256, 2}, {MTLPixelFormatRG8Unorm, 256, 352, 2}, {MTLPixelFormatRGBA32Float, 64, 1, 16}};
	for (size_t i = 0; i < sizeof(more) / sizeof(more[0]); i++) {
		MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:more[i].f width:more[i].w
											    height:more[i].h
											 mipmapped:NO];
		d.usage = MTLTextureUsageShaderRead;
		id<MTLTexture> t = [dev newTextureWithDescriptor:d];
		size_t n = (size_t)more[i].w * more[i].h * more[i].bpp;
		uint8_t *p = malloc(n);
		for (size_t j = 0; j < n; j++) {
			p[j] = (uint8_t)(j * 7);
		}
		[t replaceRegion:MTLRegionMake2D(0, 0, more[i].w, more[i].h) mipmapLevel:0 withBytes:p bytesPerRow:more[i].w * more[i].bpp];
		/* read back: uploads and reads are CPU work here, they must agree */
		uint8_t *back = calloc(1, n);
		[t getBytes:back bytesPerRow:more[i].w * more[i].bpp fromRegion:MTLRegionMake2D(0, 0, more[i].w, more[i].h) mipmapLevel:0];
		printf("frame 4: %ux%u format %lu uploaded and read back: %s\n", more[i].w, more[i].h, (unsigned long)more[i].f,
		       memcmp(p, back, n) ? "DIFFERENT" : "same");
		free(p);
		free(back);
		uploads++;
	}
	printf("frame 4: %u texture uploads in %.1f ms\n", uploads, now_ms() - t0);

	MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
	pd.vertexFunction = [lib newFunctionWithName:@"TextureRect::textureRect_vertex"];
	pd.fragmentFunction = [lib newFunctionWithName:@"TextureRect::textureRect_fragment"];
	pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
	MTLVertexDescriptor *vd = [MTLVertexDescriptor vertexDescriptor];
	vd.attributes[0].format = MTLVertexFormatFloat2;
	vd.attributes[0].offset = 0;
	vd.attributes[0].bufferIndex = 0;
	vd.attributes[1].format = MTLVertexFormatFloat2;
	vd.attributes[1].offset = 8;
	vd.attributes[1].bufferIndex = 0;
	vd.layouts[0].stride = 16;
	pd.vertexDescriptor = vd;
	NSError *e = nil;
	id<MTLRenderPipelineState> ps = [dev newRenderPipelineStateWithDescriptor:pd error:&e];
	MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new];
	id<MTLSamplerState> smp = [dev newSamplerStateWithDescriptor:sd];
	/* a quad over the target, texture v = 0 at the top */
	static const float quad[16] = {-1, -1, 0, 1, 1, -1, 1, 1, -1, 1, 0, 0, 1, 1, 1, 0};
	static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
	MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
	rp.colorAttachments[0].texture = target;
	rp.colorAttachments[0].loadAction = MTLLoadActionClear;
	rp.colorAttachments[0].storeAction = MTLStoreActionStore;
	rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 1, 1);
	id<MTLCommandBuffer> cb = [q commandBuffer];
	id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
	[enc setRenderPipelineState:ps];
	[enc setVertexBytes:quad length:sizeof(quad) atIndex:0];
	[enc setVertexBytes:identity length:sizeof(identity) atIndex:1];
	[enc setFragmentTexture:r8[1] atIndex:0];
	[enc setFragmentSamplerState:smp atIndex:0];
	[enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
	[enc endEncoding];
	t0 = now_ms();
	[cb commit];
	[cb waitUntilCompleted];
	static uint32_t img[64 * 64];
	[target getBytes:img bytesPerRow:256 fromRegion:MTLRegionMake2D(0, 0, 64, 64) mipmapLevel:0];
	unsigned red = 0, black = 0, other = 0;
	for (unsigned i = 0; i < 64 * 64; i++) {
		red += img[i] == 0xffff0000;
		black += img[i] == 0xff000000;
		other += img[i] != 0xffff0000 && img[i] != 0xff000000;
	}
	int good = ps != nil && img[16 * 64 + 16] == 0xffff0000 && img[16 * 64 + 48] == 0xff000000 && img[48 * 64 + 16] == 0xff000000 &&
		   red == 1024 && black == 3072;
	printf("frame 4 (R8 texture sampled, %.1f ms): (16,16) %08x (want ffff0000), (48,16) %08x, (16,48) %08x (want ff000000); "
	       "%u red, %u black, %u other: %s\n",
	       now_ms() - t0, img[16 * 64 + 16], img[16 * 64 + 48], img[48 * 64 + 16], red, black, other, good ? "GOOD" : "WRONG");
	return good;
}

static int
frames(id<MTLDevice> dev)
{
	id<MTLCommandQueue> q = [dev newCommandQueue];
	NSError *e = nil;
	id<MTLLibrary> lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:@ALLOY] error:&e];
	if (lib == nil) {
		printf("Alloy library: %s\n", e.description.UTF8String);
		return 1;
	}
	static const float tri[6] = {-1, -1, 1, -1, -1, 1};
	id<MTLBuffer> verts = [dev newBufferWithBytes:tri length:sizeof(tri) options:MTLResourceStorageModeShared];
	struct clear_constants k = {{0, 1, 0, 1}, 0.5f, {0}};
	id<MTLBuffer> fconst = [dev newBufferWithBytes:&k length:sizeof(k) options:MTLResourceStorageModeShared];
	printf("vertex buffer at GPU %#llx, constants at %#llx\n", verts.gpuAddress, fconst.gpuAddress);
	int good = 0, checks = 0;

	/* 1: plain */
	double t0 = now_ms();
	id<MTLRenderPipelineState> ps = clear_pipeline(dev, lib, 1, NO);
	printf("pipeline (Clear::clear_vertex / Clear::clear_fragment): %s, %.0f ms\n", ps ? "made" : "FAILED", now_ms() - t0);
	MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:64 height:64
										mipmapped:NO];
	td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
	id<MTLTexture> tex = [dev newTextureWithDescriptor:td];
	MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
	rp.colorAttachments[0].texture = tex;
	rp.colorAttachments[0].loadAction = MTLLoadActionClear;
	rp.colorAttachments[0].storeAction = MTLStoreActionStore;
	rp.colorAttachments[0].clearColor = MTLClearColorMake(1, 0, 0, 1);
	id<MTLCommandBuffer> cb = [q commandBuffer];
	id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
	encode_triangle(enc, ps, verts, fconst, &k);
	[enc endEncoding];
	__block int scheduled = 0, completed = 0;
	[cb addScheduledHandler:^(id<MTLCommandBuffer> c) {
		scheduled = 1;
	}];
	[cb addCompletedHandler:^(id<MTLCommandBuffer> c) {
		completed = 1;
	}];
	t0 = now_ms();
	[cb commit];
	[cb waitUntilCompleted];
	printf("frame 1: %.1f ms, status %lu, scheduled handler %d, completed handler %d\n", now_ms() - t0, (unsigned long)cb.status,
	       scheduled, completed);
	static uint32_t img[1334 * 1024];
	memset(img, 0, 64 * 64 * 4);
	[tex getBytes:img bytesPerRow:256 fromRegion:MTLRegionMake2D(0, 0, 64, 64) mipmapLevel:0];
	checks++;
	good += check_image("frame 1 (64x64)", img, 64, 64, 64, 0xff00ff00, 0xffff0000);

	/* 2: Maps' setup: 4x MSAA color resolved into a second texture, D32F_S8 depth/stencil cleared, memoryless */
	id<MTLRenderPipelineState> ps4 = clear_pipeline(dev, lib, 4, YES);
	MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:64 height:64
										mipmapped:NO];
	md.textureType = MTLTextureType2DMultisample;
	md.sampleCount = 4;
	md.usage = MTLTextureUsageRenderTarget;
	md.storageMode = MTLStorageModeMemoryless;
	id<MTLTexture> msaa = [dev newTextureWithDescriptor:md];
	md.pixelFormat = MTLPixelFormatDepth32Float_Stencil8;
	id<MTLTexture> ds = [dev newTextureWithDescriptor:md];
	id<MTLTexture> resolve = [dev newTextureWithDescriptor:td];
	rp = [MTLRenderPassDescriptor renderPassDescriptor];
	rp.colorAttachments[0].texture = msaa;
	rp.colorAttachments[0].resolveTexture = resolve;
	rp.colorAttachments[0].loadAction = MTLLoadActionClear;
	rp.colorAttachments[0].storeAction = MTLStoreActionMultisampleResolve;
	rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 1, 1);
	rp.depthAttachment.texture = ds;
	rp.depthAttachment.loadAction = MTLLoadActionClear;
	rp.depthAttachment.storeAction = MTLStoreActionDontCare;
	rp.depthAttachment.clearDepth = 1;
	rp.stencilAttachment.texture = ds;
	rp.stencilAttachment.loadAction = MTLLoadActionClear;
	rp.stencilAttachment.storeAction = MTLStoreActionDontCare;
	cb = [q commandBuffer];
	enc = [cb renderCommandEncoderWithDescriptor:rp];
	struct clear_constants k2 = {{1, 1, 0, 1}, 0.5f, {0}};
	memcpy(fconst.contents, &k2, sizeof(k2));
	encode_triangle(enc, ps4, verts, fconst, &k2);
	[enc endEncoding];
	t0 = now_ms();
	[cb commit];
	[cb waitUntilCompleted];
	printf("frame 2: %.1f ms\n", now_ms() - t0);
	memset(img, 0, 64 * 64 * 4);
	[resolve getBytes:img bytesPerRow:256 fromRegion:MTLRegionMake2D(0, 0, 64, 64) mipmapLevel:0];
	checks++;
	good += check_image("frame 2 (MSAA resolve, depth)", img, 64, 64, 64, 0xffffff00, 0xff0000ff);

	/* 3: into an IOSurface, as a CAMetalLayer drawable (750x1334 BGRA, like Maps') */
	unsigned W = 750, H = 1334;
	NSDictionary *props = @{
		(id)kIOSurfaceWidth : @(W),
		(id)kIOSurfaceHeight : @(H),
		(id)kIOSurfaceBytesPerElement : @4,
		(id)kIOSurfacePixelFormat : @((uint32_t)'BGRA'),
	};
	IOSurfaceRef surf = IOSurfaceCreate((__bridge CFDictionaryRef)props);
	if (surf == NULL) {
		printf("frame 3: IOSurfaceCreate failed\n");
	} else {
		MTLTextureDescriptor *sd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W
											    height:H
											 mipmapped:NO];
		sd.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
		id<MTLTexture> st = [dev newTextureWithDescriptor:sd iosurface:surf plane:0];
		rp = [MTLRenderPassDescriptor renderPassDescriptor];
		rp.colorAttachments[0].texture = st;
		rp.colorAttachments[0].loadAction = MTLLoadActionClear;
		rp.colorAttachments[0].storeAction = MTLStoreActionStore;
		rp.colorAttachments[0].clearColor = MTLClearColorMake(1, 0, 0, 1);
		cb = [q commandBuffer];
		enc = [cb renderCommandEncoderWithDescriptor:rp];
		encode_triangle(enc, ps, verts, fconst, &k);
		[enc endEncoding];
		memcpy(fconst.contents, &k, sizeof(k));
		t0 = now_ms();
		[cb commit];
		[cb waitUntilCompleted];
		printf("frame 3: %.1f ms, IOSurface %#x pitch %zu\n", now_ms() - t0, IOSurfaceGetID(surf), IOSurfaceGetBytesPerRow(surf));
		IOSurfaceLock(surf, kIOSurfaceLockReadOnly, NULL);
		checks++;
		good += check_image("frame 3 (IOSurface 750x1334)", IOSurfaceGetBaseAddress(surf), W, H,
				    (unsigned)(IOSurfaceGetBytesPerRow(surf) / 4), 0xff00ff00, 0xffff0000);
		IOSurfaceUnlock(surf, kIOSurfaceLockReadOnly, NULL);
		CFRelease(surf);
	}

	checks++;
	good += texture_frame(dev, q, lib, tex);

	/* 5: speed: 60 frames of frame 1, two in flight */
	t0 = now_ms();
	id<MTLCommandBuffer> prev = nil;
	for (int i = 0; i < 60; i++) {
		rp = [MTLRenderPassDescriptor renderPassDescriptor];
		rp.colorAttachments[0].texture = tex;
		rp.colorAttachments[0].loadAction = MTLLoadActionClear;
		rp.colorAttachments[0].storeAction = MTLStoreActionStore;
		rp.colorAttachments[0].clearColor = MTLClearColorMake(1, 0, 0, 1);
		cb = [q commandBuffer];
		enc = [cb renderCommandEncoderWithDescriptor:rp];
		encode_triangle(enc, ps, verts, fconst, &k);
		[enc endEncoding];
		[cb commit];
		[prev waitUntilCompleted];
		prev = cb;
	}
	[prev waitUntilCompleted];
	double dt = now_ms() - t0;
	printf("60 frames: %.0f ms (%.1f ms per frame)\n", dt, dt / 60);
	printf("%d of %d frames right\n", good, checks);
	return good == checks ? 0 : 2;
}

static _Atomic int done;

/* Maps' frame shape, with or without GPU memory being allocated and freed while frames run */
static int
stress(id<MTLDevice> dev, BOOL alloc, int nframes)
{
	NSError *e = nil;
	id<MTLLibrary> lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:@ALLOY] error:&e];
	id<MTLRenderPipelineState> ps = lib ? clear_pipeline(dev, lib, 4, YES) : nil;
	if (ps == nil) {
		printf("stress: no pipeline (%s)\n", e.description.UTF8String);
		return 1;
	}
	/* the pipeline was made for BGRA8Unorm; the drawable and the MSAA target are that too */
	MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
	dd.depthCompareFunction = MTLCompareFunctionLessEqual;
	dd.depthWriteEnabled = YES;
	MTLStencilDescriptor *sd = [MTLStencilDescriptor new];
	sd.stencilCompareFunction = MTLCompareFunctionAlways;
	sd.depthStencilPassOperation = MTLStencilOperationIncrementClamp;
	dd.frontFaceStencil = sd;
	dd.backFaceStencil = sd;
	id<MTLDepthStencilState> dss = [dev newDepthStencilStateWithDescriptor:dd];
	id<MTLCommandQueue> q = [dev newCommandQueue];
	unsigned W = 750, H = 1334;
	NSDictionary *props = @{
		(id)kIOSurfaceWidth : @(W),
		(id)kIOSurfaceHeight : @(H),
		(id)kIOSurfaceBytesPerElement : @4,
		(id)kIOSurfacePixelFormat : @((uint32_t)'BGRA'),
	};
	id<MTLTexture> drawables[3];
	for (int i = 0; i < 3; i++) {
		IOSurfaceRef surf = IOSurfaceCreate((__bridge CFDictionaryRef)props);
		MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W
											     height:H
											  mipmapped:NO];
		td.usage = MTLTextureUsageRenderTarget;
		drawables[i] = [dev newTextureWithDescriptor:td iosurface:surf plane:0];
		CFRelease(surf);
	}
	MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W height:H
										mipmapped:NO];
	md.textureType = MTLTextureType2DMultisample;
	md.sampleCount = 4;
	md.usage = MTLTextureUsageRenderTarget;
	md.storageMode = MTLStorageModeMemoryless;
	MTLTextureDescriptor *zd = [md copy];
	zd.pixelFormat = MTLPixelFormatDepth32Float_Stencil8;
	id<MTLTexture> msaa = [dev newTextureWithDescriptor:md], depth = [dev newTextureWithDescriptor:zd];
	static const float tri[6] = {-1, -1, 1, -1, -1, 1};
	id<MTLBuffer> verts = [dev newBufferWithBytes:tri length:sizeof(tri) options:MTLResourceStorageModeShared];
	dispatch_semaphore_t inflight = dispatch_semaphore_create(3);
	double t0 = now_ms(), tlast = t0;
	unsigned allocs = 0, targets = 0;
	for (int f = 0; f < nframes; f++) {
		@autoreleasepool {
			dispatch_semaphore_wait(inflight, DISPATCH_TIME_FOREVER);
			if (alloc && f % 20 == 19) {
				/* new render targets while the last frames still use the old ones */
				msaa = [dev newTextureWithDescriptor:md];
				depth = [dev newTextureWithDescriptor:zd];
				targets++;
			}
			MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
			rp.colorAttachments[0].texture = msaa;
			rp.colorAttachments[0].resolveTexture = drawables[f % 3];
			rp.colorAttachments[0].loadAction = MTLLoadActionClear;
			rp.colorAttachments[0].storeAction = MTLStoreActionMultisampleResolve;
			rp.colorAttachments[0].clearColor = MTLClearColorMake(1, 1, 1, 1);
			rp.depthAttachment.texture = depth;
			rp.depthAttachment.loadAction = MTLLoadActionClear;
			rp.depthAttachment.storeAction = MTLStoreActionDontCare;
			rp.depthAttachment.clearDepth = 1;
			rp.stencilAttachment.texture = depth;
			rp.stencilAttachment.loadAction = MTLLoadActionClear;
			rp.stencilAttachment.storeAction = MTLStoreActionDontCare;
			id<MTLCommandBuffer> cb = [q commandBuffer];
			id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
			[enc setRenderPipelineState:ps];
			[enc setDepthStencilState:dss];
			[enc setVertexBuffer:verts offset:0 atIndex:0];
			for (int d = 0; d < 200; d++) {
				struct clear_constants k = {{(d % 7) / 7.0f, (d % 5) / 5.0f, (d % 3) / 3.0f, 1}, 1.0f - d / 200.0f, {0}};
				if (alloc && d % 25 == 0) {
					/* a new buffer of its own (a new bo), freed once this frame has finished */
					id<MTLBuffer> b = [dev newBufferWithLength:4096u << (d % 4) options:MTLResourceStorageModeShared];
					memcpy(b.contents, &k, sizeof(k));
					[enc setVertexBuffer:b offset:0 atIndex:1];
					[enc setFragmentBuffer:b offset:0 atIndex:0];
					allocs++;
				} else {
					[enc setVertexBytes:&k length:sizeof(k) atIndex:1];
					[enc setFragmentBytes:&k length:sizeof(k) atIndex:0];
				}
				[enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
			}
			[enc endEncoding];
			[cb addCompletedHandler:^(id<MTLCommandBuffer> c) {
				done++;
				dispatch_semaphore_signal(inflight);
			}];
			[cb commit];
			if (f % 50 == 49) {
				double t = now_ms();
				printf("stress %s: frame %d, %d finished, %.1f ms per frame lately, %u new buffers, %u new target pairs\n",
				       alloc ? "alloc" : "render", f + 1, (int)done, (t - tlast) / 50, allocs, targets);
				tlast = t;
			}
		}
	}
	for (int i = 0; i < 3; i++) {
		dispatch_semaphore_wait(inflight, DISPATCH_TIME_FOREVER);
	}
	printf("stress %s: %d frames in %.0f ms: DONE\n", alloc ? "alloc" : "render", nframes, now_ms() - t0);
	/* back to its starting value: libdispatch traps on a semaphore freed below it */
	for (int i = 0; i < 3; i++) {
		dispatch_semaphore_signal(inflight);
	}
	return 0;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		/* sweetmtl-test's own log lines on stderr too (SweetMetal does that for this program) */
	setvbuf(stdout, NULL, _IOLBF, 0);
		id<MTLDevice> dev = get_device();
		if (dev == nil) {
			return 1;
		}
		printf("registryID %#llx, Apple4 %d, Apple5 %d, maxThreads %lu\n", dev.registryID, [dev supportsFamily:MTLGPUFamilyApple4],
		       [dev supportsFamily:MTLGPUFamilyApple5], (unsigned long)dev.maxThreadsPerThreadgroup.width);
		if (argc > 1 && strcmp(argv[1], "translate") == 0) {
			return translate_all(dev, argc, argv);
		}
		if (argc > 2 && strcmp(argv[1], "stress") == 0) {
			return stress(dev, strcmp(argv[2], "alloc") == 0, argc > 3 ? atoi(argv[3]) : 600);
		}
		int r = frames(dev);
		/* a method SweetMetal lacks: must be logged as MISSING and answer nil, not crash */
		id h = [(id)dev newHeapWithDescriptor:[MTLHeapDescriptor new]];
		printf("newHeapWithDescriptor -> %p (expected nil, logged as MISSING)\n", (__bridge void *)h);
		return r;
	}
}
