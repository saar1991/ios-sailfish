/* SweetMetal: queues, command buffers, encoders, pipeline states (stage 1: recorded, nothing runs). */
#import "sweetmtl.h"
#include <mach/mach_time.h>
#include <stdatomic.h>

static const char *
fname(id<MTLFunction> f)
{
	return f ? f.name.UTF8String : "-";
}

/* ------------------------------------------------------------------------------- pipeline states */
@implementation SweetMTLRenderPipelineState {
	MTLRenderPipelineDescriptor *_desc;
}
- (instancetype)initWithDevice:(id<MTLDevice>)device descriptor:(MTLRenderPipelineDescriptor *)d
{
	if ((self = [super initWithDevice:device])) {
		_desc = [d copy];
		self.label = d.label;
		static _Atomic int n;
		int i = atomic_fetch_add(&n, 1);
		if (i < 400) {
			MTLRenderPipelineColorAttachmentDescriptor *c0 = d.colorAttachments[0];
			int ncol = 0;
			for (int k = 0; k < 8; k++) {
				ncol += d.colorAttachments[k].pixelFormat != MTLPixelFormatInvalid;
			}
			NSUInteger nattr = 0, nlayout = 0;
			for (int k = 0; k < 31; k++) {
				nattr += d.vertexDescriptor.attributes[k].format != MTLVertexFormatInvalid;
				nlayout += d.vertexDescriptor.layouts[k].stride != 0;
			}
			SweetMTLFunction *vf = (SweetMTLFunction *)d.vertexFunction, *ff = (SweetMTLFunction *)d.fragmentFunction;
			sweetmtl_log("sweetmtl: pipeline %d: %s / %s constants %d/%d, colors %d (%s blend %d), depth %s stencil %s, samples %lu,"
				     " vertex attributes %lu in %lu buffers%s",
				     i, fname(d.vertexFunction), fname(d.fragmentFunction),
				     [vf isKindOfClass:SweetMTLFunction.class] && vf.constantValues != nil,
				     [ff isKindOfClass:SweetMTLFunction.class] && ff.constantValues != nil, ncol,
				     sweetmtl_format_name(c0.pixelFormat), c0.blendingEnabled, sweetmtl_format_name(d.depthAttachmentPixelFormat),
				     sweetmtl_format_name(d.stencilAttachmentPixelFormat), (unsigned long)d.rasterSampleCount,
				     (unsigned long)nattr, (unsigned long)nlayout, d.label ? [NSString stringWithFormat:@" '%@'", d.label].UTF8String : "");
		}
	}
	return self;
}
- (NSUInteger)maxTotalThreadsPerThreadgroup
{
	return 512;
}
- (BOOL)threadgroupSizeMatchesTileSize
{
	return NO;
}
- (NSUInteger)imageblockSampleLength
{
	return 0;
}
- (BOOL)supportIndirectCommandBuffers
{
	return NO;
}
- (MTLResourceID)gpuResourceID
{
	return (MTLResourceID){(uint64_t)(uintptr_t)self};
}
@end

@implementation SweetMTLComputePipelineState
- (instancetype)initWithDevice:(id<MTLDevice>)device function:(id<MTLFunction>)f
{
	if ((self = [super initWithDevice:device])) {
		SWEET_LOGN(40, "sweetmtl: compute pipeline %s", fname(f));
	}
	return self;
}
- (NSUInteger)maxTotalThreadsPerThreadgroup
{
	return 512;
}
- (NSUInteger)threadExecutionWidth
{
	return 16;
}
- (NSUInteger)staticThreadgroupMemoryLength
{
	return 0;
}
- (BOOL)supportIndirectCommandBuffers
{
	return NO;
}
- (MTLResourceID)gpuResourceID
{
	return (MTLResourceID){(uint64_t)(uintptr_t)self};
}
@end

/* ------------------------------------------------------------------------------- encoders */
@interface SweetMTLEncoder : SweetMTLObject
@property (nonatomic) unsigned calls;
@end

@implementation SweetMTLEncoder
- (void)endEncoding
{
	SWEET_TRACE();
}
- (void)pushDebugGroup:(NSString *)s
{
}
- (void)popDebugGroup
{
}
- (void)insertDebugSignpost:(NSString *)s
{
}
@end

@interface SweetMTLRenderEncoder : SweetMTLEncoder <MTLRenderCommandEncoder>
@property (nonatomic) unsigned draws;
@property (nonatomic) unsigned *drawCounter; /* the command buffer's */
@end

@implementation SweetMTLRenderEncoder
- (void)setRenderPipelineState:(id<MTLRenderPipelineState>)p
{
}
- (void)setVertexBuffer:(id<MTLBuffer>)b offset:(NSUInteger)o atIndex:(NSUInteger)i
{
}
- (void)setVertexBufferOffset:(NSUInteger)o atIndex:(NSUInteger)i
{
}
- (void)setVertexBytes:(const void *)p length:(NSUInteger)n atIndex:(NSUInteger)i
{
}
- (void)setVertexBuffers:(id<MTLBuffer> const[])b offsets:(const NSUInteger[])o withRange:(NSRange)r
{
}
- (void)setVertexTexture:(id<MTLTexture>)t atIndex:(NSUInteger)i
{
}
- (void)setVertexSamplerState:(id<MTLSamplerState>)s atIndex:(NSUInteger)i
{
}
- (void)setFragmentBuffer:(id<MTLBuffer>)b offset:(NSUInteger)o atIndex:(NSUInteger)i
{
}
- (void)setFragmentBufferOffset:(NSUInteger)o atIndex:(NSUInteger)i
{
}
- (void)setFragmentBytes:(const void *)p length:(NSUInteger)n atIndex:(NSUInteger)i
{
}
- (void)setFragmentBuffers:(id<MTLBuffer> const[])b offsets:(const NSUInteger[])o withRange:(NSRange)r
{
}
- (void)setFragmentTexture:(id<MTLTexture>)t atIndex:(NSUInteger)i
{
}
- (void)setFragmentTextures:(id<MTLTexture> const[])t withRange:(NSRange)r
{
}
- (void)setFragmentSamplerState:(id<MTLSamplerState>)s atIndex:(NSUInteger)i
{
}
- (void)setFragmentSamplerStates:(id<MTLSamplerState> const[])s withRange:(NSRange)r
{
}
- (void)setDepthStencilState:(id<MTLDepthStencilState>)s
{
}
- (void)setStencilReferenceValue:(uint32_t)v
{
}
- (void)setStencilFrontReferenceValue:(uint32_t)f backReferenceValue:(uint32_t)b
{
}
- (void)setCullMode:(MTLCullMode)m
{
}
- (void)setFrontFacingWinding:(MTLWinding)w
{
}
- (void)setTriangleFillMode:(MTLTriangleFillMode)m
{
}
- (void)setDepthClipMode:(MTLDepthClipMode)m
{
}
- (void)setDepthBias:(float)b slopeScale:(float)s clamp:(float)c
{
}
- (void)setViewport:(MTLViewport)v
{
}
- (void)setViewports:(const MTLViewport[])v count:(NSUInteger)n
{
}
- (void)setScissorRect:(MTLScissorRect)r
{
}
- (void)setScissorRects:(const MTLScissorRect[])r count:(NSUInteger)n
{
}
- (void)setBlendColorRed:(float)r green:(float)g blue:(float)b alpha:(float)a
{
}
- (void)setVisibilityResultMode:(MTLVisibilityResultMode)m offset:(NSUInteger)o
{
	SWEET_TRACE();
}
- (void)useResource:(id<MTLResource>)r usage:(MTLResourceUsage)u
{
}
- (void)useResource:(id<MTLResource>)r usage:(MTLResourceUsage)u stages:(MTLRenderStages)s
{
}
- (void)memoryBarrierWithScope:(MTLBarrierScope)s afterStages:(MTLRenderStages)a beforeStages:(MTLRenderStages)b
{
	SWEET_TRACE();
}
- (void)updateFence:(id<MTLFence>)f afterStages:(MTLRenderStages)s
{
	SWEET_TRACE();
}
- (void)waitForFence:(id<MTLFence>)f beforeStages:(MTLRenderStages)s
{
	SWEET_TRACE();
}
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)s vertexCount:(NSUInteger)n
{
	SWEET_TRACE();
	_draws++;
	if (_drawCounter) {
		(*_drawCounter)++;
	}
}
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)s vertexCount:(NSUInteger)n instanceCount:(NSUInteger)i
{
	SWEET_TRACE();
	_draws++;
	if (_drawCounter) {
		(*_drawCounter)++;
	}
}
- (void)drawPrimitives:(MTLPrimitiveType)t
	   vertexStart:(NSUInteger)s
	   vertexCount:(NSUInteger)n
	 instanceCount:(NSUInteger)i
	  baseInstance:(NSUInteger)b
{
	SWEET_TRACE();
	_draws++;
	if (_drawCounter) {
		(*_drawCounter)++;
	}
}
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t
		   indexCount:(NSUInteger)n
		    indexType:(MTLIndexType)it
		  indexBuffer:(id<MTLBuffer>)ib
	    indexBufferOffset:(NSUInteger)o
{
	SWEET_TRACE();
	_draws++;
	if (_drawCounter) {
		(*_drawCounter)++;
	}
}
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t
		   indexCount:(NSUInteger)n
		    indexType:(MTLIndexType)it
		  indexBuffer:(id<MTLBuffer>)ib
	    indexBufferOffset:(NSUInteger)o
		instanceCount:(NSUInteger)i
{
	SWEET_TRACE();
	_draws++;
	if (_drawCounter) {
		(*_drawCounter)++;
	}
}
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t
		   indexCount:(NSUInteger)n
		    indexType:(MTLIndexType)it
		  indexBuffer:(id<MTLBuffer>)ib
	    indexBufferOffset:(NSUInteger)o
		instanceCount:(NSUInteger)i
		   baseVertex:(NSInteger)bv
		 baseInstance:(NSUInteger)bi
{
	SWEET_TRACE();
	_draws++;
	if (_drawCounter) {
		(*_drawCounter)++;
	}
}
- (void)drawPrimitives:(MTLPrimitiveType)t indirectBuffer:(id<MTLBuffer>)b indirectBufferOffset:(NSUInteger)o
{
	SWEET_TRACE();
	_draws++;
	if (_drawCounter) {
		(*_drawCounter)++;
	}
}
@end

@interface SweetMTLBlitEncoder : SweetMTLEncoder <MTLBlitCommandEncoder>
@end

@implementation SweetMTLBlitEncoder
- (void)copyFromBuffer:(id<MTLBuffer>)src sourceOffset:(NSUInteger)so toBuffer:(id<MTLBuffer>)dst destinationOffset:(NSUInteger)d size:(NSUInteger)n
{
	SWEET_TRACE();
	/* CPU memory in stage 1: do it, so data the app copies around is right when we draw for real */
	memcpy((uint8_t *)dst.contents + d, (const uint8_t *)src.contents + so, n);
}
- (void)copyFromBuffer:(id<MTLBuffer>)src
	       sourceOffset:(NSUInteger)so
	  sourceBytesPerRow:(NSUInteger)bpr
	sourceBytesPerImage:(NSUInteger)bpi
		 sourceSize:(MTLSize)size
		  toTexture:(id<MTLTexture>)dst
	   destinationSlice:(NSUInteger)slice
	   destinationLevel:(NSUInteger)level
	  destinationOrigin:(MTLOrigin)origin
{
	SWEET_TRACE();
	[dst replaceRegion:MTLRegionMake3D(origin.x, origin.y, origin.z, size.width, size.height, size.depth)
	       mipmapLevel:level
		     slice:slice
		 withBytes:(const uint8_t *)src.contents + so
	       bytesPerRow:bpr
	     bytesPerImage:bpi];
}
- (void)copyFromTexture:(id<MTLTexture>)src
	     sourceSlice:(NSUInteger)ss
	     sourceLevel:(NSUInteger)sl
	    sourceOrigin:(MTLOrigin)so
	      sourceSize:(MTLSize)size
	       toTexture:(id<MTLTexture>)dst
	destinationSlice:(NSUInteger)ds
	destinationLevel:(NSUInteger)dl
       destinationOrigin:(MTLOrigin)dorg
{
	SWEET_TRACE();
}
- (void)copyFromTexture:(id<MTLTexture>)src toTexture:(id<MTLTexture>)dst
{
	SWEET_TRACE();
}
- (void)copyFromTexture:(id<MTLTexture>)src
		 sourceSlice:(NSUInteger)ss
		 sourceLevel:(NSUInteger)sl
		sourceOrigin:(MTLOrigin)so
		  sourceSize:(MTLSize)size
		    toBuffer:(id<MTLBuffer>)dst
	   destinationOffset:(NSUInteger)d
      destinationBytesPerRow:(NSUInteger)bpr
    destinationBytesPerImage:(NSUInteger)bpi
{
	SWEET_TRACE();
}
- (void)generateMipmapsForTexture:(id<MTLTexture>)t
{
	SWEET_TRACE();
}
- (void)fillBuffer:(id<MTLBuffer>)b range:(NSRange)r value:(uint8_t)v
{
	SWEET_TRACE();
	memset((uint8_t *)b.contents + r.location, v, r.length);
}
- (void)synchronizeResource:(id<MTLResource>)r
{
}
- (void)updateFence:(id<MTLFence>)f
{
	SWEET_TRACE();
}
- (void)waitForFence:(id<MTLFence>)f
{
	SWEET_TRACE();
}
- (void)optimizeContentsForGPUAccess:(id<MTLTexture>)t
{
}
@end

@interface SweetMTLComputeEncoder : SweetMTLEncoder <MTLComputeCommandEncoder>
@end

@implementation SweetMTLComputeEncoder
- (MTLDispatchType)dispatchType
{
	return MTLDispatchTypeSerial;
}
- (void)setComputePipelineState:(id<MTLComputePipelineState>)p
{
}
- (void)setBuffer:(id<MTLBuffer>)b offset:(NSUInteger)o atIndex:(NSUInteger)i
{
}
- (void)setBufferOffset:(NSUInteger)o atIndex:(NSUInteger)i
{
}
- (void)setBytes:(const void *)p length:(NSUInteger)n atIndex:(NSUInteger)i
{
}
- (void)setTexture:(id<MTLTexture>)t atIndex:(NSUInteger)i
{
}
- (void)setSamplerState:(id<MTLSamplerState>)s atIndex:(NSUInteger)i
{
}
- (void)setThreadgroupMemoryLength:(NSUInteger)n atIndex:(NSUInteger)i
{
}
- (void)dispatchThreadgroups:(MTLSize)g threadsPerThreadgroup:(MTLSize)t
{
	SWEET_TRACE();
}
- (void)dispatchThreads:(MTLSize)g threadsPerThreadgroup:(MTLSize)t
{
	SWEET_TRACE();
}
- (void)useResource:(id<MTLResource>)r usage:(MTLResourceUsage)u
{
}
- (void)memoryBarrierWithScope:(MTLBarrierScope)s
{
	SWEET_TRACE();
}
- (void)updateFence:(id<MTLFence>)f
{
	SWEET_TRACE();
}
- (void)waitForFence:(id<MTLFence>)f
{
	SWEET_TRACE();
}
@end

@interface SweetMTLParallelEncoder : SweetMTLEncoder <MTLParallelRenderCommandEncoder>
@end

@implementation SweetMTLParallelEncoder
- (id<MTLRenderCommandEncoder>)renderCommandEncoder
{
	SWEET_TRACE();
	return [[SweetMTLRenderEncoder alloc] initWithDevice:self.device];
}
@end

/* ------------------------------------------------------------------------------- command buffers */
@interface SweetMTLCommandBuffer : SweetMTLObject <MTLCommandBuffer>
- (instancetype)initWithQueue:(SweetMTLCommandQueue *)q retained:(BOOL)retained;
@end

@implementation SweetMTLCommandQueue {
	dispatch_queue_t _queue;
}
- (instancetype)initWithDevice:(id<MTLDevice>)device
{
	if ((self = [super initWithDevice:device])) {
		_queue = dispatch_queue_create("sweetmtl.queue", DISPATCH_QUEUE_SERIAL);
	}
	return self;
}
- (dispatch_queue_t)completionQueue
{
	return _queue;
}
- (id<MTLCommandBuffer>)commandBuffer
{
	SWEET_TRACE();
	return [[SweetMTLCommandBuffer alloc] initWithQueue:self retained:YES];
}
- (id<MTLCommandBuffer>)commandBufferWithUnretainedReferences
{
	SWEET_TRACE();
	return [[SweetMTLCommandBuffer alloc] initWithQueue:self retained:NO];
}
- (id<MTLCommandBuffer>)commandBufferWithDescriptor:(MTLCommandBufferDescriptor *)d
{
	SWEET_TRACE();
	return [[SweetMTLCommandBuffer alloc] initWithQueue:self retained:d.retainedReferences];
}
- (void)insertDebugCaptureBoundary
{
}
@end

@implementation SweetMTLCommandBuffer {
	SweetMTLCommandQueue *_queue;
	BOOL _retained;
	_Atomic MTLCommandBufferStatus _status;
	NSMutableArray *_scheduled, *_completed, *_drawables;
	dispatch_semaphore_t _done, _sched;
	CFTimeInterval _start, _end;
	unsigned _encoders, _draws;
}
- (instancetype)initWithQueue:(SweetMTLCommandQueue *)q retained:(BOOL)retained
{
	if ((self = [super initWithDevice:q.device])) {
		_queue = q;
		_retained = retained;
		_scheduled = [NSMutableArray array];
		_completed = [NSMutableArray array];
		_drawables = [NSMutableArray array];
		_done = dispatch_semaphore_create(0);
		_sched = dispatch_semaphore_create(0);
	}
	return self;
}
- (id<MTLCommandQueue>)commandQueue
{
	return _queue;
}
- (BOOL)retainedReferences
{
	return _retained;
}
- (MTLCommandBufferErrorOption)errorOptions
{
	return MTLCommandBufferErrorOptionNone;
}
- (MTLCommandBufferStatus)status
{
	return _status;
}
- (NSError *)error
{
	return nil;
}
- (id<MTLLogContainer>)logs
{
	return nil;
}
- (CFTimeInterval)kernelStartTime
{
	return _start;
}
- (CFTimeInterval)kernelEndTime
{
	return _end;
}
- (CFTimeInterval)GPUStartTime
{
	return _start;
}
- (CFTimeInterval)GPUEndTime
{
	return _end;
}
- (void)pushDebugGroup:(NSString *)s
{
}
- (void)popDebugGroup
{
}
- (void)addScheduledHandler:(MTLCommandBufferHandler)block
{
	SWEET_TRACE();
	@synchronized(self) {
		[_scheduled addObject:[block copy]];
	}
}
- (void)addCompletedHandler:(MTLCommandBufferHandler)block
{
	SWEET_TRACE();
	@synchronized(self) {
		[_completed addObject:[block copy]];
	}
}
- (void)presentDrawable:(id<MTLDrawable>)drawable
{
	SWEET_TRACE();
	SWEET_LOGN(5, "sweetmtl: present %s %p", object_getClassName(drawable), (__bridge void *)drawable);
	[_drawables addObject:drawable];
}
- (void)presentDrawable:(id<MTLDrawable>)drawable atTime:(CFTimeInterval)t
{
	SWEET_TRACE();
	[_drawables addObject:drawable];
}
- (void)presentDrawable:(id<MTLDrawable>)drawable afterMinimumDuration:(CFTimeInterval)d
{
	SWEET_TRACE();
	[_drawables addObject:drawable];
}
- (void)encodeSignalEvent:(id<MTLEvent>)event value:(uint64_t)value
{
	SWEET_TRACE();
	SWEET_LOGN(5, "sweetmtl: signal event %s value %llu", object_getClassName(event), value);
	[_completed addObject:[^(id<MTLCommandBuffer> cb) {
		if ([(id)event respondsToSelector:@selector(setSignaledValue:)]) {
			[(id<MTLSharedEvent>)event setSignaledValue:value];
		}
	} copy]];
}
- (void)encodeWaitForEvent:(id<MTLEvent>)event value:(uint64_t)value
{
	SWEET_TRACE();
}
- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)d
{
	SWEET_TRACE();
	_encoders++;
	MTLRenderPassColorAttachmentDescriptor *c = d.colorAttachments[0];
	SWEET_LOGN(6, "sweetmtl: render pass resolve %s %s", c.resolveTexture ? sweetmtl_format_name(c.resolveTexture.pixelFormat) : "-",
		   c.resolveTexture.iosurface ? "(IOSurface)" : "");
	SWEET_LOGN(30, "sweetmtl: render pass color0 %s %lux%lu load %lu store %lu clear %.2f,%.2f,%.2f,%.2f depth %s load %lu store %lu",
		   c.texture ? sweetmtl_format_name(c.texture.pixelFormat) : "-", (unsigned long)c.texture.width,
		   (unsigned long)c.texture.height, (unsigned long)c.loadAction, (unsigned long)c.storeAction, c.clearColor.red,
		   c.clearColor.green, c.clearColor.blue, c.clearColor.alpha,
		   d.depthAttachment.texture ? sweetmtl_format_name(d.depthAttachment.texture.pixelFormat) : "-",
		   (unsigned long)d.depthAttachment.loadAction, (unsigned long)d.depthAttachment.storeAction);
	SweetMTLRenderEncoder *e = [[SweetMTLRenderEncoder alloc] initWithDevice:self.device];
	e.drawCounter = &_draws;
	return e;
}
- (id<MTLParallelRenderCommandEncoder>)parallelRenderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)d
{
	SWEET_TRACE();
	_encoders++;
	return [[SweetMTLParallelEncoder alloc] initWithDevice:self.device];
}
- (id<MTLBlitCommandEncoder>)blitCommandEncoder
{
	SWEET_TRACE();
	_encoders++;
	return [[SweetMTLBlitEncoder alloc] initWithDevice:self.device];
}
- (id<MTLBlitCommandEncoder>)blitCommandEncoderWithDescriptor:(MTLBlitPassDescriptor *)d
{
	SWEET_TRACE();
	return [self blitCommandEncoder];
}
- (id<MTLComputeCommandEncoder>)computeCommandEncoder
{
	SWEET_TRACE();
	_encoders++;
	return [[SweetMTLComputeEncoder alloc] initWithDevice:self.device];
}
- (id<MTLComputeCommandEncoder>)computeCommandEncoderWithDispatchType:(MTLDispatchType)t
{
	SWEET_TRACE();
	return [self computeCommandEncoder];
}
- (id<MTLComputeCommandEncoder>)computeCommandEncoderWithDescriptor:(MTLComputePassDescriptor *)d
{
	SWEET_TRACE();
	return [self computeCommandEncoder];
}
- (void)enqueue
{
	SWEET_TRACE();
	MTLCommandBufferStatus s = MTLCommandBufferStatusNotEnqueued;
	atomic_compare_exchange_strong(&_status, &s, MTLCommandBufferStatusEnqueued);
}
- (void)commit
{
	SWEET_TRACE();
	static _Atomic unsigned commits;
	unsigned n = atomic_fetch_add(&commits, 1);
	if (n < 5 || (n & (n - 1)) == 0) {
		sweetmtl_log("sweetmtl: commit %u (%u encoders, %u draws, %lu drawables)", n, _encoders, _draws, (unsigned long)_drawables.count);
	}
	_status = MTLCommandBufferStatusCommitted;
	dispatch_async(_queue.completionQueue, ^{
		self->_start = CACurrentMediaTime();
		self->_status = MTLCommandBufferStatusScheduled;
		NSArray *sched, *done;
		@synchronized(self) {
			sched = [self->_scheduled copy];
		}
		for (MTLCommandBufferHandler h in sched) {
			h(self);
		}
		dispatch_semaphore_signal(self->_sched);
		for (id<MTLDrawable> d in self->_drawables) {
			[d present];
		}
		self->_end = CACurrentMediaTime();
		self->_status = MTLCommandBufferStatusCompleted;
		@synchronized(self) {
			done = [self->_completed copy];
		}
		for (MTLCommandBufferHandler h in done) {
			h(self);
		}
		dispatch_semaphore_signal(self->_done);
	});
}
- (void)waitUntilScheduled
{
	SWEET_TRACE();
	if (_status < MTLCommandBufferStatusScheduled) {
		dispatch_semaphore_wait(_sched, DISPATCH_TIME_FOREVER);
		dispatch_semaphore_signal(_sched);
	}
}
- (void)waitUntilCompleted
{
	SWEET_TRACE();
	if (_status < MTLCommandBufferStatusCompleted) {
		dispatch_semaphore_wait(_done, DISPATCH_TIME_FOREVER);
		dispatch_semaphore_signal(_done);
	}
}
@end
