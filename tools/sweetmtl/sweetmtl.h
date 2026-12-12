/*
 * SweetMetal: a Metal driver for the WP210's Mali-G610.
 *
 * Metal.framework finds it through the kernel's IOAcceleratorES service (xnu 0333):
 * MetalPluginName climbs out of /System/Library/Extensions to /var/mobile/gpu/SweetMetal.bundle,
 * MetalPluginClassName is SweetMTLPrincipal, whose -initWithAcceleratorPort: returns the device
 * (as AGXPrincipalDevice does for the iPhone 8's driver).
 *
 * Stage 2 draws on the GPU: AIR (the functions' LLVM bitcode) is translated to NIR (sweetmtl_air.c) and
 * compiled by Mesa's panfrost, which also runs the command lists (sweetmtl_pipe.c; the Mali through
 * sweet_panthor and the kernel's SweetMali, as backboardd's sweetgl does). Without the GPU (no SweetMali,
 * or /var/mobile/gpu/sweetmtl-record present) it is the stage 1 recording driver: everything exists,
 * command buffers complete at once, nothing is drawn.
 * The log shows what an app (Maps' VectorKit) asks for: first use of each method, methods we lack
 * (forwarded, answered with zeros), libraries, pipelines, textures. Log lines start with "sweetmtl"
 * and go to /dev/null, which the kernel copies to its log (0333).
 */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#import <IOSurface/IOSurfaceRef.h>
#import <IOKit/IOKitLib.h>
#import <objc/runtime.h>

#include "sweetmtl_pipe.h"

/* the process's GPU device (made at the first call), or NULL: stage 1, nothing drawn */
struct smtl_dev *sweetmtl_gpu(void);

@protocol MTLDeviceSPI <MTLDevice>
@end

void sweetmtl_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* "first -[Class sel]" once per method */
#define SWEET_TRACE()                                                                                  \
	do {                                                                                           \
		static int sweet_once_;                                                                \
		if (!sweet_once_) {                                                                    \
			sweet_once_ = 1;                                                               \
			sweetmtl_log("sweetmtl: first -[%s %s]", object_getClassName(self), sel_getName(_cmd)); \
		}                                                                                      \
	} while (0)
/* at most n lines from this place */
#define SWEET_LOGN(n, ...)                                                                             \
	do {                                                                                           \
		static int sweet_cnt_;                                                                 \
		if (sweet_cnt_ < (n)) {                                                                \
			sweet_cnt_++;                                                                  \
			sweetmtl_log(__VA_ARGS__);                                                     \
		}                                                                                      \
	} while (0)

const char *sweetmtl_format_name(MTLPixelFormat f);
uint32_t sweetmtl_format_bytes(MTLPixelFormat f, uint32_t *block_w, uint32_t *block_h);

/* base of every SweetMetal object: label, device, and a logger for methods we do not have */
@interface SweetMTLObject : NSObject
@property (nonatomic, copy) NSString *label;
@property (nonatomic, readonly, strong) id<MTLDevice> device;
- (instancetype)initWithDevice:(id<MTLDevice>)device;
@end

@interface SweetMTLDevice : SweetMTLObject <MTLDevice, MTLDeviceSPI>
- (instancetype)initWithPort:(io_service_t)port;
@end

/*
 * Metal's plugin loader only takes a class for which [class isSubclassOfClass:_MTLDevice] (Metal's
 * device base class, exported by Metal; linked with -U, looked up at load time). The principal is
 * never initialized as an _MTLDevice: its -initWithAcceleratorPort: returns a SweetMTLDevice (an
 * NSObject) and keeps the principal object alive for good, so _MTLDevice's -dealloc never runs on it.
 */
@interface _MTLDevice : NSObject
@end

@interface SweetMTLPrincipal : _MTLDevice
- (instancetype)initWithAcceleratorPort:(io_service_t)port;
@end

@interface SweetMTLBuffer : SweetMTLObject <MTLBuffer>
- (instancetype)initWithDevice:(id<MTLDevice>)device length:(NSUInteger)length options:(MTLResourceOptions)options
			 bytes:(void *)bytes deallocator:(void (^)(void *, NSUInteger))dealloc;
/* the GPU buffer (NULL in stage 1) */
@property (nonatomic, readonly) struct smtl_res *res;
/* app memory (newBufferWithBytesNoCopy:): copied into the GPU buffer at each commit that uses it */
- (void)syncToGPU;
@property (nonatomic, readonly) BOOL noCopy;
@end

@interface SweetMTLTexture : SweetMTLObject <MTLTexture>
- (instancetype)initWithDevice:(id<MTLDevice>)device descriptor:(MTLTextureDescriptor *)d iosurface:(IOSurfaceRef)s
			 plane:(NSUInteger)plane buffer:(SweetMTLBuffer *)buffer offset:(NSUInteger)offset
		   bytesPerRow:(NSUInteger)bpr;
/* the GPU texture (NULL in stage 1, or for a format the Mali lacks) */
@property (nonatomic, readonly) struct smtl_res *res;
/* a texture over a buffer's memory: its contents copied into the GPU texture at each commit that uses it */
- (void)syncToGPU;
@property (nonatomic, readonly) BOOL fromBuffer;
@end

@interface SweetMTLSamplerState : SweetMTLObject <MTLSamplerState>
- (instancetype)initWithDevice:(id<MTLDevice>)device descriptor:(MTLSamplerDescriptor *)d;
@property (nonatomic, readonly) struct smtl_smp *smp;
@end

@interface SweetMTLDepthStencilState : SweetMTLObject <MTLDepthStencilState>
- (instancetype)initWithDevice:(id<MTLDevice>)device descriptor:(MTLDepthStencilDescriptor *)d;
@property (nonatomic, readonly) struct smtl_dsa *dsa;
@end

@interface SweetMTLFence : SweetMTLObject <MTLFence>
@end

@interface SweetMTLEvent : SweetMTLObject <MTLSharedEvent>
@end

@interface SweetMTLLibrary : SweetMTLObject <MTLLibrary>
+ (instancetype)libraryWithDevice:(id<MTLDevice>)device data:(NSData *)data path:(NSString *)path error:(NSError **)error;
@end

@interface SweetMTLFunction : SweetMTLObject <MTLFunction>
@property (nonatomic, readonly) NSString *name;
@property (nonatomic, readonly) MTLFunctionType functionType;
@property (nonatomic, readonly) MTLFunctionConstantValues *constantValues;
@property (nonatomic, readonly) NSData *bitcode;
/* for smtl_pso_new: bitcode, name, the function constant lookup (valid while the function lives) */
- (struct smtl_function)smtlFunction;
@end

@interface SweetMTLRenderPipelineState : SweetMTLObject <MTLRenderPipelineState>
- (instancetype)initWithDevice:(id<MTLDevice>)device descriptor:(MTLRenderPipelineDescriptor *)d;
/* the translated pipeline (NULL in stage 1, or when translation failed: its draws are skipped) */
@property (nonatomic, readonly) struct smtl_pso *pso;
@end

@interface SweetMTLComputePipelineState : SweetMTLObject <MTLComputePipelineState>
- (instancetype)initWithDevice:(id<MTLDevice>)device function:(id<MTLFunction>)f;
@end

@interface SweetMTLCommandQueue : SweetMTLObject <MTLCommandQueue>
@end

NSError *sweetmtl_error(NSString *domain, NSInteger code, NSString *fmt, ...);
