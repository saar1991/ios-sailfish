/* SweetMetal: the principal class Metal.framework instantiates, and the device. */
#import "sweetmtl.h"
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define ALLOW_FILE "/private/var/mobile/gpu/sweetmtl-allow"
/* present: stage 1 (recording, nothing drawn) even when the GPU is there */
#define RECORD_FILE "/private/var/mobile/gpu/sweetmtl-record"

struct smtl_dev *
sweetmtl_gpu(void)
{
	static dispatch_once_t once;
	static struct smtl_dev *dev;
	dispatch_once(&once, ^{
		if (access(RECORD_FILE, F_OK) == 0) {
			sweetmtl_log("sweetmtl: %s present: recording only, nothing is drawn", RECORD_FILE);
			return;
		}
		char err[256] = "";
		dev = smtl_dev_create(err, sizeof(err));
		if (dev == NULL) {
			sweetmtl_log("sweetmtl: no GPU (%s): recording only, nothing is drawn", err);
		}
	});
	return dev;
}

/* processes allowed to get the device: the allow list file (one name per line), else only the test tool */
static BOOL
allowed(const char *name)
{
	FILE *f = fopen(ALLOW_FILE, "r");
	if (f == NULL) {
		return strcmp(name, "sweetmtl-test") == 0;
	}
	char line[128];
	BOOL ok = NO;
	while (!ok && fgets(line, sizeof(line), f) != NULL) {
		line[strcspn(line, "\r\n \t")] = '\0';
		ok = line[0] != '\0' && line[0] != '#' && strcmp(line, name) == 0;
	}
	fclose(f);
	return ok;
}

@implementation SweetMTLPrincipal
- (instancetype)initWithAcceleratorPort:(io_service_t)port
{
	/* never released (see sweetmtl.h): one small object per process */
	static NSMutableArray *keep;
	@synchronized(SweetMTLPrincipal.class) {
		if (keep == nil) {
			keep = [NSMutableArray array];
		}
		[keep addObject:self];
	}
	const char *name = getprogname();
	if (!allowed(name)) {
		sweetmtl_log("sweetmtl: %s (pid %d) not on the allow list: no Metal device", name, getpid());
		return nil;
	}
	Dl_info di = {0};
	dladdr((const void *)sweetmtl_log, &di);
	sweetmtl_log("sweetmtl: device for %s (pid %d), driver at %p, built " __DATE__ " " __TIME__, name, getpid(), di.dli_fbase);
	struct smtl_dev *gpu = sweetmtl_gpu();
	sweetmtl_log("sweetmtl: %s", gpu ? "stage 2: drawing on the Mali-G610 (panfrost)" : "stage 1: recording, nothing is drawn");
	return (id)[[SweetMTLDevice alloc] initWithPort:port];
}
@end

@implementation SweetMTLDevice {
	io_service_t _port;
	uint64_t _registryID;
	_Atomic uint64_t _allocated;
}

- (instancetype)initWithPort:(io_service_t)port
{
	if ((self = [super initWithDevice:(id<MTLDevice>)self])) {
		_port = port;
		IOObjectRetain(port);
		IORegistryEntryGetRegistryEntryID(port, &_registryID);
	}
	return self;
}

- (NSString *)name
{
	SWEET_TRACE();
	return @"Mali-G610 MC6 (SweetMetal)";
}
- (uint64_t)registryID
{
	SWEET_TRACE();
	return _registryID;
}
- (io_service_t)acceleratorPort
{
	SWEET_TRACE();
	return _port;
}
- (MTLSize)maxThreadsPerThreadgroup
{
	SWEET_TRACE();
	return MTLSizeMake(512, 512, 512);
}
- (BOOL)isLowPower
{
	return NO;
}
- (BOOL)isHeadless
{
	return NO;
}
- (BOOL)isRemovable
{
	return NO;
}
- (BOOL)hasUnifiedMemory
{
	return YES;
}
- (uint64_t)recommendedMaxWorkingSetSize
{
	SWEET_TRACE();
	return 1ull << 30;
}
- (NSUInteger)currentAllocatedSize
{
	SWEET_TRACE();
	return (NSUInteger)_allocated;
}
- (NSUInteger)maxBufferLength
{
	SWEET_TRACE();
	return 256u << 20;
}
- (NSUInteger)maxThreadgroupMemoryLength
{
	SWEET_TRACE();
	return 16384;
}
- (NSUInteger)maxArgumentBufferSamplerCount
{
	return 16;
}
- (MTLReadWriteTextureTier)readWriteTextureSupport
{
	SWEET_TRACE();
	return MTLReadWriteTextureTier1;
}
- (MTLArgumentBuffersTier)argumentBuffersSupport
{
	SWEET_TRACE();
	return MTLArgumentBuffersTier1;
}
- (BOOL)supportsFamily:(MTLGPUFamily)f
{
	/* an A11-class GPU (Apple4), like the iPhone 8 whose system this is */
	BOOL yes = (f >= MTLGPUFamilyApple1 && f <= MTLGPUFamilyApple4) || (f >= MTLGPUFamilyCommon1 && f <= MTLGPUFamilyCommon3);
	SWEET_LOGN(24, "sweetmtl: supportsFamily %ld -> %d", (long)f, yes);
	return yes;
}
- (BOOL)supportsFeatureSet:(MTLFeatureSet)fs
{
	/* iOS feature sets up to GPUFamily4_v2 (15); macOS/tvOS sets are 10000+ */
	BOOL yes = (NSUInteger)fs <= 15;
	SWEET_LOGN(24, "sweetmtl: supportsFeatureSet %lu -> %d", (unsigned long)fs, yes);
	return yes;
}
- (BOOL)supportsTextureSampleCount:(NSUInteger)n
{
	SWEET_LOGN(8, "sweetmtl: supportsTextureSampleCount %lu", (unsigned long)n);
	return n == 1 || n == 2 || n == 4;
}
- (BOOL)supportsVertexAmplificationCount:(NSUInteger)n
{
	return n == 1;
}
- (BOOL)supportsRasterizationRateMapWithLayerCount:(NSUInteger)n
{
	return NO;
}
- (BOOL)supportsCounterSampling:(MTLCounterSamplingPoint)p
{
	return NO;
}
- (NSArray *)counterSets
{
	return @[];
}
- (void)initLimits
{
	/* Metal's MTLAddDevice calls these on every device it registers; ours has nothing to set up */
}
- (void)initFeatureQueries
{
}
- (BOOL)supportsMemorylessRenderTargets
{
	SWEET_TRACE();
	return YES;
}
- (id)newPipelineLibraryWithFilePath:(NSString *)path error:(NSError **)error
{
	SWEET_TRACE();
	SWEET_LOGN(4, "sweetmtl: pipeline library %s: not supported (precompiled pipelines are AGX code)", path.UTF8String);
	if (error) {
		*error = [NSError errorWithDomain:@"MTLLibraryErrorDomain" code:1 userInfo:nil];
	}
	return nil;
}
- (BOOL)isDepth24Stencil8PixelFormatSupported
{
	return NO;
}
- (BOOL)areRasterOrderGroupsSupported
{
	return NO;
}
- (BOOL)areProgrammableSamplePositionsSupported
{
	return NO;
}
- (BOOL)areBarycentricCoordsSupported
{
	return NO;
}
- (BOOL)supportsShaderBarycentricCoordinates
{
	return NO;
}
- (BOOL)supports32BitFloatFiltering
{
	return NO;
}
- (BOOL)supports32BitMSAA
{
	return NO;
}
- (BOOL)supportsBCTextureCompression
{
	return NO;
}
- (BOOL)supportsQueryTextureLOD
{
	return YES;
}
- (BOOL)supportsPullModelInterpolation
{
	return NO;
}
- (BOOL)supportsRaytracing
{
	return NO;
}
- (BOOL)supportsRaytracingFromRender
{
	return NO;
}
- (BOOL)supportsPrimitiveMotionBlur
{
	return NO;
}
- (BOOL)supportsFunctionPointers
{
	return NO;
}
- (BOOL)supportsFunctionPointersFromRender
{
	return NO;
}
- (BOOL)supportsDynamicLibraries
{
	return NO;
}
- (BOOL)supportsRenderDynamicLibraries
{
	return NO;
}
- (NSUInteger)sparseTileSizeInBytes
{
	return 0;
}
- (NSUInteger)minimumLinearTextureAlignmentForPixelFormat:(MTLPixelFormat)f
{
	return 64;
}
- (NSUInteger)minimumTextureBufferAlignmentForPixelFormat:(MTLPixelFormat)f
{
	return 64;
}
- (MTLSizeAndAlign)heapBufferSizeAndAlignWithLength:(NSUInteger)length options:(MTLResourceOptions)options
{
	SWEET_TRACE();
	return (MTLSizeAndAlign){(length + 4095) & ~(NSUInteger)4095, 4096};
}
- (MTLSizeAndAlign)heapTextureSizeAndAlignWithDescriptor:(MTLTextureDescriptor *)d
{
	SWEET_TRACE();
	uint32_t bw, bh, b = sweetmtl_format_bytes(d.pixelFormat, &bw, &bh);
	NSUInteger size = 0;
	for (NSUInteger l = 0; l < MAX(d.mipmapLevelCount, 1); l++) {
		NSUInteger w = MAX(d.width >> l, 1), h = MAX(d.height >> l, 1);
		size += ((w + bw - 1) / bw) * ((h + bh - 1) / bh) * b * MAX(d.depth, 1);
	}
	size *= MAX(d.arrayLength, 1) * (d.textureType == MTLTextureTypeCube ? 6 : 1) * MAX(d.sampleCount, 1);
	return (MTLSizeAndAlign){(size + 4095) & ~(NSUInteger)4095, 4096};
}
- (void)getDefaultSamplePositions:(MTLSamplePosition *)positions count:(NSUInteger)count
{
	static const float p4[4][2] = {{0.375f, 0.125f}, {0.875f, 0.375f}, {0.125f, 0.625f}, {0.625f, 0.875f}};
	static const float p2[2][2] = {{0.25f, 0.25f}, {0.75f, 0.75f}};
	for (NSUInteger i = 0; i < count; i++) {
		const float *p = count == 4 ? p4[i] : count == 2 ? p2[i] : (const float[2]){0.5f, 0.5f};
		positions[i] = MTLSamplePositionMake(p[0], p[1]);
	}
}

/* ------------------------------------------------------------------ queues */
- (id<MTLCommandQueue>)newCommandQueue
{
	SWEET_TRACE();
	return [[SweetMTLCommandQueue alloc] initWithDevice:self];
}
- (id<MTLCommandQueue>)newCommandQueueWithMaxCommandBufferCount:(NSUInteger)n
{
	SWEET_TRACE();
	return [[SweetMTLCommandQueue alloc] initWithDevice:self];
}

/* ------------------------------------------------------------------ resources */
- (id<MTLBuffer>)newBufferWithLength:(NSUInteger)length options:(MTLResourceOptions)options
{
	SWEET_TRACE();
	SWEET_LOGN(20, "sweetmtl: buffer %lu bytes options %#lx", (unsigned long)length, (unsigned long)options);
	_allocated += length;
	return [[SweetMTLBuffer alloc] initWithDevice:self length:length options:options bytes:NULL deallocator:nil];
}
- (id<MTLBuffer>)newBufferWithBytes:(const void *)p length:(NSUInteger)length options:(MTLResourceOptions)options
{
	SWEET_TRACE();
	SWEET_LOGN(20, "sweetmtl: buffer with bytes %lu options %#lx", (unsigned long)length, (unsigned long)options);
	_allocated += length;
	SweetMTLBuffer *b = [[SweetMTLBuffer alloc] initWithDevice:self length:length options:options bytes:NULL deallocator:nil];
	if (b != nil && p != NULL) {
		memcpy(b.contents, p, length);
	}
	return b;
}
- (id<MTLBuffer>)newBufferWithBytesNoCopy:(void *)p length:(NSUInteger)length options:(MTLResourceOptions)options
			      deallocator:(void (^)(void *, NSUInteger))dealloc
{
	SWEET_TRACE();
	SWEET_LOGN(20, "sweetmtl: buffer no-copy %p %lu options %#lx", p, (unsigned long)length, (unsigned long)options);
	return [[SweetMTLBuffer alloc] initWithDevice:self length:length options:options bytes:p deallocator:dealloc];
}
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)d
{
	SWEET_TRACE();
	return [[SweetMTLTexture alloc] initWithDevice:self descriptor:d iosurface:NULL plane:0 buffer:nil offset:0 bytesPerRow:0];
}
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)d iosurface:(IOSurfaceRef)s plane:(NSUInteger)plane
{
	SWEET_TRACE();
	return [[SweetMTLTexture alloc] initWithDevice:self descriptor:d iosurface:s plane:plane buffer:nil offset:0 bytesPerRow:0];
}
- (id<MTLSamplerState>)newSamplerStateWithDescriptor:(MTLSamplerDescriptor *)d
{
	SWEET_TRACE();
	return [[SweetMTLSamplerState alloc] initWithDevice:self descriptor:d];
}
- (id<MTLDepthStencilState>)newDepthStencilStateWithDescriptor:(MTLDepthStencilDescriptor *)d
{
	SWEET_TRACE();
	return [[SweetMTLDepthStencilState alloc] initWithDevice:self descriptor:d];
}
- (id<MTLFence>)newFence
{
	SWEET_TRACE();
	return [[SweetMTLFence alloc] initWithDevice:self];
}
- (id<MTLEvent>)newEvent
{
	SWEET_TRACE();
	return [[SweetMTLEvent alloc] initWithDevice:self];
}
- (id<MTLSharedEvent>)newSharedEvent
{
	SWEET_TRACE();
	return [[SweetMTLEvent alloc] initWithDevice:self];
}

/* ------------------------------------------------------------------ libraries */
- (id<MTLLibrary>)newLibraryWithURL:(NSURL *)url error:(NSError **)error
{
	SWEET_TRACE();
	NSData *d = [NSData dataWithContentsOfURL:url options:NSDataReadingMappedIfSafe error:error];
	if (d == nil) {
		sweetmtl_log("sweetmtl: library %s: cannot read", url.path.UTF8String);
		return nil;
	}
	return [SweetMTLLibrary libraryWithDevice:self data:d path:url.path error:error];
}
- (id<MTLLibrary>)newLibraryWithFile:(NSString *)path error:(NSError **)error
{
	SWEET_TRACE();
	return [self newLibraryWithURL:[NSURL fileURLWithPath:path] error:error];
}
- (id<MTLLibrary>)newLibraryWithData:(dispatch_data_t)data error:(NSError **)error
{
	SWEET_TRACE();
	return [SweetMTLLibrary libraryWithDevice:self data:(NSData *)data path:@"(data)" error:error];
}
- (id<MTLLibrary>)newDefaultLibraryWithBundle:(NSBundle *)bundle error:(NSError **)error
{
	SWEET_TRACE();
	NSString *p = [bundle pathForResource:@"default" ofType:@"metallib"];
	if (p == nil) {
		if (error) {
			*error = sweetmtl_error(@"MTLLibraryErrorDomain", 6, @"no default.metallib in %@", bundle.bundlePath);
		}
		return nil;
	}
	return [self newLibraryWithURL:[NSURL fileURLWithPath:p] error:error];
}
- (id<MTLLibrary>)newDefaultLibrary
{
	SWEET_TRACE();
	return [self newDefaultLibraryWithBundle:NSBundle.mainBundle error:NULL];
}
- (id<MTLLibrary>)newLibraryWithSource:(NSString *)source options:(MTLCompileOptions *)options error:(NSError **)error
{
	SWEET_TRACE();
	if (error) {
		*error = sweetmtl_error(@"MTLLibraryErrorDomain", 3, @"Metal source compilation is not supported yet (%lu characters)",
					(unsigned long)source.length);
	}
	return nil;
}
- (void)newLibraryWithSource:(NSString *)source
		     options:(MTLCompileOptions *)options
	   completionHandler:(MTLNewLibraryCompletionHandler)handler
{
	SWEET_TRACE();
	NSError *e = nil;
	id<MTLLibrary> l = [self newLibraryWithSource:source options:options error:&e];
	handler(l, e);
}
- (id<MTLBinaryArchive>)newBinaryArchiveWithDescriptor:(MTLBinaryArchiveDescriptor *)d error:(NSError **)error
{
	SWEET_TRACE();
	if (error) {
		*error = sweetmtl_error(@"MTLBinaryArchiveDomain", 1, @"binary archives are not supported (url %@)", d.url);
	}
	return nil;
}

/* ------------------------------------------------------------------ pipelines */
- (id<MTLRenderPipelineState>)newRenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)d error:(NSError **)error
{
	SWEET_TRACE();
	return [[SweetMTLRenderPipelineState alloc] initWithDevice:self descriptor:d];
}
- (id<MTLRenderPipelineState>)newRenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)d
							   options:(MTLPipelineOption)options
							reflection:(MTLAutoreleasedRenderPipelineReflection *)reflection
							     error:(NSError **)error
{
	SWEET_TRACE();
	if (reflection) {
		*reflection = nil;
	}
	return [[SweetMTLRenderPipelineState alloc] initWithDevice:self descriptor:d];
}
- (void)newRenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)d
			   completionHandler:(MTLNewRenderPipelineStateCompletionHandler)handler
{
	SWEET_TRACE();
	handler([[SweetMTLRenderPipelineState alloc] initWithDevice:self descriptor:d], nil);
}
- (void)newRenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)d
				     options:(MTLPipelineOption)options
			   completionHandler:(MTLNewRenderPipelineStateWithReflectionCompletionHandler)handler
{
	SWEET_TRACE();
	handler([[SweetMTLRenderPipelineState alloc] initWithDevice:self descriptor:d], nil, nil);
}
- (id<MTLComputePipelineState>)newComputePipelineStateWithFunction:(id<MTLFunction>)f error:(NSError **)error
{
	SWEET_TRACE();
	return [[SweetMTLComputePipelineState alloc] initWithDevice:self function:f];
}
- (id<MTLComputePipelineState>)newComputePipelineStateWithFunction:(id<MTLFunction>)f
							     options:(MTLPipelineOption)options
							  reflection:(MTLAutoreleasedComputePipelineReflection *)reflection
							       error:(NSError **)error
{
	SWEET_TRACE();
	if (reflection) {
		*reflection = nil;
	}
	return [[SweetMTLComputePipelineState alloc] initWithDevice:self function:f];
}
- (void)newComputePipelineStateWithFunction:(id<MTLFunction>)f
			  completionHandler:(MTLNewComputePipelineStateCompletionHandler)handler
{
	SWEET_TRACE();
	handler([[SweetMTLComputePipelineState alloc] initWithDevice:self function:f], nil);
}
- (id<MTLComputePipelineState>)newComputePipelineStateWithDescriptor:(MTLComputePipelineDescriptor *)d
							       options:(MTLPipelineOption)options
							    reflection:(MTLAutoreleasedComputePipelineReflection *)reflection
								 error:(NSError **)error
{
	SWEET_TRACE();
	if (reflection) {
		*reflection = nil;
	}
	return [[SweetMTLComputePipelineState alloc] initWithDevice:self function:d.computeFunction];
}

/* sweetmtl-test: translate (and compile) one function; nil when it went through, else the error */
- (NSString *)sweetTranslateFunction:(id<MTLFunction>)f compile:(BOOL)compile summary:(NSString **)summary
{
	struct smtl_dev *gpu = sweetmtl_gpu();
	if (gpu == NULL) {
		return @"no GPU";
	}
	if (![(id)f isKindOfClass:SweetMTLFunction.class]) {
		return @"not a SweetMetal function";
	}
	struct smtl_function sf = [(SweetMTLFunction *)f smtlFunction];
	if (sf.bitcode == NULL) {
		return @"no bitcode";
	}
	char msg[512] = "";
	const char *dir = getenv("SWEETMTL_NIR_DIR");
	int r = smtl_translate_test(gpu, &sf, compile, dir && dir[0] ? dir : NULL, msg, sizeof(msg));
	if (summary) {
		*summary = @(msg);
	}
	return r == 0 ? nil : @(msg);
}

- (void)dealloc
{
	IOObjectRelease(_port);
}
@end
