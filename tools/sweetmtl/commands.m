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
	struct smtl_pso *_pso;
}
- (struct smtl_pso *)pso
{
	return _pso;
}
- (void)dealloc
{
	smtl_pso_free(_pso);
}
/* the GPU pipeline: both functions translated (sweetmtl_air.c), blend and vertex layout */
- (void)makeGPUPipeline:(MTLRenderPipelineDescriptor *)d index:(int)i
{
	struct smtl_dev *gpu = sweetmtl_gpu();
	SweetMTLFunction *vf = (SweetMTLFunction *)d.vertexFunction, *ff = (SweetMTLFunction *)d.fragmentFunction;
	if (gpu == NULL) {
		return;
	}
	if (![vf isKindOfClass:SweetMTLFunction.class] || (ff != nil && ![ff isKindOfClass:SweetMTLFunction.class])) {
		SWEET_LOGN(10, "sweetmtl: pipeline %d: functions not from a SweetMetal library", i);
		return;
	}
	struct smtl_pso_desc pd;
	memset(&pd, 0, sizeof(pd));
	pd.vertex = [vf smtlFunction];
	if (ff != nil) {
		pd.fragment = [ff smtlFunction];
	}
	for (int k = 0; k < 8; k++) {
		MTLRenderPipelineColorAttachmentDescriptor *c = d.colorAttachments[k];
		pd.color_format[k] = (unsigned)c.pixelFormat;
		pd.blend[k] = (struct smtl_blend_desc){
			.enable = c.blendingEnabled,
			.rgb_op = (unsigned)c.rgbBlendOperation,
			.alpha_op = (unsigned)c.alphaBlendOperation,
			.rgb_src = (unsigned)c.sourceRGBBlendFactor,
			.rgb_dst = (unsigned)c.destinationRGBBlendFactor,
			.alpha_src = (unsigned)c.sourceAlphaBlendFactor,
			.alpha_dst = (unsigned)c.destinationAlphaBlendFactor,
			.write_mask = (unsigned)c.writeMask,
		};
	}
	pd.depth_format = (unsigned)d.depthAttachmentPixelFormat;
	pd.stencil_format = (unsigned)d.stencilAttachmentPixelFormat;
	pd.alpha_to_coverage = d.alphaToCoverageEnabled;
	pd.sample_count = (unsigned)d.rasterSampleCount;
	MTLVertexDescriptor *vd = d.vertexDescriptor;
	for (int k = 0; vd != nil && k < 31; k++) {
		MTLVertexAttributeDescriptor *a = vd.attributes[k];
		pd.attr[k].format = (unsigned)a.format;
		pd.attr[k].offset = (unsigned)a.offset;
		pd.attr[k].buffer = (unsigned)a.bufferIndex;
		MTLVertexBufferLayoutDescriptor *l = vd.layouts[k];
		pd.layout[k].stride = (unsigned)l.stride;
		pd.layout[k].step_function = (unsigned)l.stepFunction;
		pd.layout[k].step_rate = (unsigned)l.stepRate;
	}
	pd.label = d.label.UTF8String;
	char err[512] = "";
	CFTimeInterval t0 = CACurrentMediaTime();
	_pso = smtl_pso_new(gpu, &pd, err, sizeof(err));
	CFTimeInterval t1 = CACurrentMediaTime();
	if (_pso == NULL) {
		sweetmtl_log("sweetmtl: pipeline %d FAILED (%s / %s): %s", i, fname(vf), fname(ff), err);
	} else {
		SWEET_LOGN(200, "sweetmtl: pipeline %d on the GPU in %.0f ms%s%s", i, (t1 - t0) * 1000, err[0] ? "; " : "", err);
	}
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
		[self makeGPUPipeline:d index:i];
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
@class SweetMTLCommandBuffer;

@interface SweetMTLCommandBuffer : SweetMTLObject <MTLCommandBuffer>
- (instancetype)initWithQueue:(SweetMTLCommandQueue *)q retained:(BOOL)retained;
/* the GPU command list (NULL in stage 1) */
@property (nonatomic, readonly) struct smtl_cmds *cmds;
@property (nonatomic) unsigned draws;
/* a buffer or texture whose contents must be copied to the GPU when the command buffer is committed */
- (void)needsSync:(id)resource;
@end

@interface SweetMTLEncoder : SweetMTLObject
@property (nonatomic, strong) SweetMTLCommandBuffer *commandBuffer;
@property (nonatomic) struct smtl_cmds *cmds;
- (instancetype)initWithCommandBuffer:(SweetMTLCommandBuffer *)cb;
@end

@implementation SweetMTLEncoder
- (instancetype)initWithCommandBuffer:(SweetMTLCommandBuffer *)cb
{
	if ((self = [super initWithDevice:cb.device])) {
		_commandBuffer = cb;
		_cmds = cb.cmds;
	}
	return self;
}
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
/* the GPU buffer of an MTLBuffer (no-copy buffers synced at commit) */
- (struct smtl_res *)bufferRes:(id<MTLBuffer>)b
{
	if (![(id)b isKindOfClass:SweetMTLBuffer.class]) {
		return NULL;
	}
	SweetMTLBuffer *sb = (SweetMTLBuffer *)b;
	if (sb.noCopy) {
		[_commandBuffer needsSync:sb];
	}
	return sb.res;
}
- (struct smtl_res *)textureRes:(id<MTLTexture>)t
{
	if (![(id)t isKindOfClass:SweetMTLTexture.class]) {
		return NULL;
	}
	SweetMTLTexture *st = (SweetMTLTexture *)t;
	if (st.fromBuffer) {
		[_commandBuffer needsSync:st];
	}
	return st.res;
}
@end

enum { VS = 0, FS = 1, CS = 2 };

@interface SweetMTLRenderEncoder : SweetMTLEncoder <MTLRenderCommandEncoder>
@property (nonatomic) BOOL inParallel; /* a parallel encoder's child: the parent begins and ends the pass */
@end

@implementation SweetMTLRenderEncoder
- (void)endEncoding
{
	SWEET_TRACE();
	if (self.cmds && !_inParallel) {
		smtl_cmd_render_end(self.cmds);
	}
	self.cmds = NULL;
}
- (void)setRenderPipelineState:(id<MTLRenderPipelineState>)p
{
	if (self.cmds) {
		smtl_cmd_pso(self.cmds, [(id)p isKindOfClass:SweetMTLRenderPipelineState.class] ? ((SweetMTLRenderPipelineState *)p).pso : NULL);
	}
}
- (void)buffer:(id<MTLBuffer>)b offset:(NSUInteger)o index:(NSUInteger)i stage:(unsigned)st
{
	if (self.cmds && i < 31) {
		smtl_cmd_buffer(self.cmds, st, (unsigned)i, [self bufferRes:b], o);
	}
}
- (void)bytes:(const void *)p length:(NSUInteger)n index:(NSUInteger)i stage:(unsigned)st
{
	if (self.cmds && i < 31) {
		smtl_cmd_bytes(self.cmds, st, (unsigned)i, p, n);
	}
}
- (void)texture:(id<MTLTexture>)t index:(NSUInteger)i stage:(unsigned)st
{
	if (self.cmds && i < 32) {
		smtl_cmd_texture(self.cmds, st, (unsigned)i, [self textureRes:t]);
	}
}
- (void)sampler:(id<MTLSamplerState>)s index:(NSUInteger)i stage:(unsigned)st
{
	if (self.cmds && i < 16) {
		smtl_cmd_sampler(self.cmds, st, (unsigned)i, [(id)s isKindOfClass:SweetMTLSamplerState.class] ? ((SweetMTLSamplerState *)s).smp : NULL);
	}
}
- (void)setVertexBuffer:(id<MTLBuffer>)b offset:(NSUInteger)o atIndex:(NSUInteger)i
{
	[self buffer:b offset:o index:i stage:VS];
}
- (void)setVertexBufferOffset:(NSUInteger)o atIndex:(NSUInteger)i
{
	if (self.cmds && i < 31) {
		smtl_cmd_buffer_offset(self.cmds, VS, (unsigned)i, o);
	}
}
- (void)setVertexBytes:(const void *)p length:(NSUInteger)n atIndex:(NSUInteger)i
{
	[self bytes:p length:n index:i stage:VS];
}
- (void)setVertexBuffers:(id<MTLBuffer> const[])b offsets:(const NSUInteger[])o withRange:(NSRange)r
{
	for (NSUInteger k = 0; k < r.length; k++) {
		[self buffer:b[k] offset:o[k] index:r.location + k stage:VS];
	}
}
- (void)setVertexTexture:(id<MTLTexture>)t atIndex:(NSUInteger)i
{
	[self texture:t index:i stage:VS];
}
- (void)setVertexTextures:(id<MTLTexture> const[])t withRange:(NSRange)r
{
	for (NSUInteger k = 0; k < r.length; k++) {
		[self texture:t[k] index:r.location + k stage:VS];
	}
}
- (void)setVertexSamplerState:(id<MTLSamplerState>)s atIndex:(NSUInteger)i
{
	[self sampler:s index:i stage:VS];
}
- (void)setVertexSamplerStates:(id<MTLSamplerState> const[])s withRange:(NSRange)r
{
	for (NSUInteger k = 0; k < r.length; k++) {
		[self sampler:s[k] index:r.location + k stage:VS];
	}
}
- (void)setVertexSamplerState:(id<MTLSamplerState>)s lodMinClamp:(float)lo lodMaxClamp:(float)hi atIndex:(NSUInteger)i
{
	[self sampler:s index:i stage:VS];
}
- (void)setFragmentBuffer:(id<MTLBuffer>)b offset:(NSUInteger)o atIndex:(NSUInteger)i
{
	[self buffer:b offset:o index:i stage:FS];
}
- (void)setFragmentBufferOffset:(NSUInteger)o atIndex:(NSUInteger)i
{
	if (self.cmds && i < 31) {
		smtl_cmd_buffer_offset(self.cmds, FS, (unsigned)i, o);
	}
}
- (void)setFragmentBytes:(const void *)p length:(NSUInteger)n atIndex:(NSUInteger)i
{
	[self bytes:p length:n index:i stage:FS];
}
- (void)setFragmentBuffers:(id<MTLBuffer> const[])b offsets:(const NSUInteger[])o withRange:(NSRange)r
{
	for (NSUInteger k = 0; k < r.length; k++) {
		[self buffer:b[k] offset:o[k] index:r.location + k stage:FS];
	}
}
- (void)setFragmentTexture:(id<MTLTexture>)t atIndex:(NSUInteger)i
{
	[self texture:t index:i stage:FS];
}
- (void)setFragmentTextures:(id<MTLTexture> const[])t withRange:(NSRange)r
{
	for (NSUInteger k = 0; k < r.length; k++) {
		[self texture:t[k] index:r.location + k stage:FS];
	}
}
- (void)setFragmentSamplerState:(id<MTLSamplerState>)s atIndex:(NSUInteger)i
{
	[self sampler:s index:i stage:FS];
}
- (void)setFragmentSamplerStates:(id<MTLSamplerState> const[])s withRange:(NSRange)r
{
	for (NSUInteger k = 0; k < r.length; k++) {
		[self sampler:s[k] index:r.location + k stage:FS];
	}
}
- (void)setFragmentSamplerState:(id<MTLSamplerState>)s lodMinClamp:(float)lo lodMaxClamp:(float)hi atIndex:(NSUInteger)i
{
	[self sampler:s index:i stage:FS];
}
- (void)setDepthStencilState:(id<MTLDepthStencilState>)s
{
	if (self.cmds) {
		smtl_cmd_dsa(self.cmds, [(id)s isKindOfClass:SweetMTLDepthStencilState.class] ? ((SweetMTLDepthStencilState *)s).dsa : NULL);
	}
}
- (void)setStencilReferenceValue:(uint32_t)v
{
	if (self.cmds) {
		smtl_cmd_stencil_ref(self.cmds, v, v);
	}
}
- (void)setStencilFrontReferenceValue:(uint32_t)f backReferenceValue:(uint32_t)b
{
	if (self.cmds) {
		smtl_cmd_stencil_ref(self.cmds, f, b);
	}
}
- (void)setCullMode:(MTLCullMode)m
{
	if (self.cmds) {
		smtl_cmd_cull(self.cmds, (unsigned)m);
	}
}
- (void)setFrontFacingWinding:(MTLWinding)w
{
	if (self.cmds) {
		smtl_cmd_winding(self.cmds, (unsigned)w);
	}
}
- (void)setTriangleFillMode:(MTLTriangleFillMode)m
{
	if (self.cmds) {
		smtl_cmd_fill(self.cmds, (unsigned)m);
	}
}
- (void)setDepthClipMode:(MTLDepthClipMode)m
{
	if (self.cmds) {
		smtl_cmd_depth_clip(self.cmds, (unsigned)m);
	}
}
- (void)setDepthBias:(float)b slopeScale:(float)s clamp:(float)c
{
	if (self.cmds) {
		smtl_cmd_depth_bias(self.cmds, b, s, c);
	}
}
- (void)setViewport:(MTLViewport)v
{
	if (self.cmds) {
		smtl_cmd_viewport(self.cmds, v.originX, v.originY, v.width, v.height, v.znear, v.zfar);
	}
}
- (void)setViewports:(const MTLViewport[])v count:(NSUInteger)n
{
	if (n > 0) {
		[self setViewport:v[0]];
	}
}
- (void)setScissorRect:(MTLScissorRect)r
{
	if (self.cmds) {
		smtl_cmd_scissor(self.cmds, (unsigned)r.x, (unsigned)r.y, (unsigned)r.width, (unsigned)r.height);
	}
}
- (void)setScissorRects:(const MTLScissorRect[])r count:(NSUInteger)n
{
	if (n > 0) {
		[self setScissorRect:r[0]];
	}
}
- (void)setBlendColorRed:(float)r green:(float)g blue:(float)b alpha:(float)a
{
	if (self.cmds) {
		smtl_cmd_blend_color(self.cmds, r, g, b, a);
	}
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
- (void)useResources:(const id<MTLResource>[])r count:(NSUInteger)n usage:(MTLResourceUsage)u
{
}
- (void)memoryBarrierWithScope:(MTLBarrierScope)s afterStages:(MTLRenderStages)a beforeStages:(MTLRenderStages)b
{
	SWEET_TRACE();
}
/* one queue, executed in order: fences hold by themselves */
- (void)updateFence:(id<MTLFence>)f afterStages:(MTLRenderStages)s
{
	SWEET_TRACE();
}
- (void)waitForFence:(id<MTLFence>)f beforeStages:(MTLRenderStages)s
{
	SWEET_TRACE();
}
- (void)countDraw
{
	self.commandBuffer.draws++;
}
- (void)drawPrimitives:(MTLPrimitiveType)t
	   vertexStart:(NSUInteger)s
	   vertexCount:(NSUInteger)n
	 instanceCount:(NSUInteger)i
	  baseInstance:(NSUInteger)b
{
	SWEET_TRACE();
	[self countDraw];
	if (self.cmds && n > 0 && i > 0) {
		smtl_cmd_draw(self.cmds, (unsigned)t, (unsigned)s, (unsigned)n, (unsigned)i, (unsigned)b);
	}
}
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)s vertexCount:(NSUInteger)n
{
	[self drawPrimitives:t vertexStart:s vertexCount:n instanceCount:1 baseInstance:0];
}
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)s vertexCount:(NSUInteger)n instanceCount:(NSUInteger)i
{
	[self drawPrimitives:t vertexStart:s vertexCount:n instanceCount:i baseInstance:0];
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
	[self countDraw];
	struct smtl_res *r = self.cmds ? [self bufferRes:ib] : NULL;
	if (self.cmds && r != NULL && n > 0 && i > 0) {
		smtl_cmd_draw_indexed(self.cmds, (unsigned)t, (unsigned)n, it == MTLIndexTypeUInt16 ? 2 : 4, r, o, (unsigned)i, (int)bv,
				      (unsigned)bi);
	}
}
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t
		   indexCount:(NSUInteger)n
		    indexType:(MTLIndexType)it
		  indexBuffer:(id<MTLBuffer>)ib
	    indexBufferOffset:(NSUInteger)o
{
	[self drawIndexedPrimitives:t indexCount:n indexType:it indexBuffer:ib indexBufferOffset:o instanceCount:1 baseVertex:0 baseInstance:0];
}
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t
		   indexCount:(NSUInteger)n
		    indexType:(MTLIndexType)it
		  indexBuffer:(id<MTLBuffer>)ib
	    indexBufferOffset:(NSUInteger)o
		instanceCount:(NSUInteger)i
{
	[self drawIndexedPrimitives:t indexCount:n indexType:it indexBuffer:ib indexBufferOffset:o instanceCount:i baseVertex:0 baseInstance:0];
}
- (void)drawPrimitives:(MTLPrimitiveType)t indirectBuffer:(id<MTLBuffer>)b indirectBufferOffset:(NSUInteger)o
{
	SWEET_TRACE();
	[self countDraw];
	SWEET_LOGN(5, "sweetmtl: indirect draw: not supported yet, skipped");
}
@end

@interface SweetMTLBlitEncoder : SweetMTLEncoder <MTLBlitCommandEncoder>
@end

@implementation SweetMTLBlitEncoder
- (void)endEncoding
{
	SWEET_TRACE();
	self.cmds = NULL;
}
- (void)copyFromBuffer:(id<MTLBuffer>)src sourceOffset:(NSUInteger)so toBuffer:(id<MTLBuffer>)dst destinationOffset:(NSUInteger)d size:(NSUInteger)n
{
	SWEET_TRACE();
	if (self.cmds) {
		struct smtl_res *s = [self bufferRes:src], *t = [self bufferRes:dst];
		if (s && t && n) {
			smtl_cmd_copy_buffer(self.cmds, s, so, t, d, n);
		}
		return;
	}
	/* stage 1: CPU memory */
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
	if (self.cmds) {
		struct smtl_res *s = [self bufferRes:src], *t = [self textureRes:dst];
		if (s && t) {
			smtl_cmd_copy_buffer_to_texture(self.cmds, s, so, bpr, bpi, (unsigned)size.width, (unsigned)size.height,
							(unsigned)size.depth, t, (unsigned)slice, (unsigned)level, (unsigned)origin.x,
							(unsigned)origin.y, (unsigned)origin.z);
		}
		return;
	}
	[dst replaceRegion:MTLRegionMake3D(origin.x, origin.y, origin.z, size.width, size.height, size.depth)
	       mipmapLevel:level
		     slice:slice
		 withBytes:(const uint8_t *)src.contents + so
	       bytesPerRow:bpr
	     bytesPerImage:bpi];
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
		    options:(MTLBlitOption)options
{
	[self copyFromBuffer:src sourceOffset:so sourceBytesPerRow:bpr sourceBytesPerImage:bpi sourceSize:size toTexture:dst
	    destinationSlice:slice destinationLevel:level destinationOrigin:origin];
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
	if (self.cmds) {
		struct smtl_res *s = [self textureRes:src], *t = [self textureRes:dst];
		if (s && t) {
			smtl_cmd_copy_texture(self.cmds, s, (unsigned)ss, (unsigned)sl, (unsigned)so.x, (unsigned)so.y, (unsigned)so.z,
					      (unsigned)size.width, (unsigned)size.height, (unsigned)size.depth, t, (unsigned)ds, (unsigned)dl,
					      (unsigned)dorg.x, (unsigned)dorg.y, (unsigned)dorg.z);
		}
	}
}
- (void)copyFromTexture:(id<MTLTexture>)src
	     sourceSlice:(NSUInteger)ss
	     sourceLevel:(NSUInteger)sl
	       toTexture:(id<MTLTexture>)dst
	destinationSlice:(NSUInteger)ds
	destinationLevel:(NSUInteger)dl
	      sliceCount:(NSUInteger)nslices
	      levelCount:(NSUInteger)nlevels
{
	SWEET_TRACE();
	struct smtl_res *s = self.cmds ? [self textureRes:src] : NULL, *t = self.cmds ? [self textureRes:dst] : NULL;
	if (s == NULL || t == NULL) {
		return;
	}
	BOOL is3d = src.textureType == MTLTextureType3D;
	for (NSUInteger l = 0; l < nlevels; l++) {
		NSUInteger w = MAX(src.width >> (sl + l), 1), h = MAX(src.height >> (sl + l), 1);
		NSUInteger d = is3d ? MAX(src.depth >> (sl + l), 1) : nslices;
		smtl_cmd_copy_texture(self.cmds, s, (unsigned)ss, (unsigned)(sl + l), 0, 0, 0, (unsigned)w, (unsigned)h, (unsigned)d, t,
				      (unsigned)ds, (unsigned)(dl + l), 0, 0, 0);
	}
}
- (void)copyFromTexture:(id<MTLTexture>)src toTexture:(id<MTLTexture>)dst
{
	NSUInteger slices = src.textureType == MTLTextureTypeCube || src.textureType == MTLTextureTypeCubeArray ? src.arrayLength * 6
											      : src.arrayLength;
	[self copyFromTexture:src sourceSlice:0 sourceLevel:0 toTexture:dst destinationSlice:0 destinationLevel:0
		   sliceCount:MAX(slices, 1)
		   levelCount:MIN(src.mipmapLevelCount, dst.mipmapLevelCount)];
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
	SWEET_LOGN(5, "sweetmtl: texture-to-buffer copy: not supported yet, skipped");
}
- (void)generateMipmapsForTexture:(id<MTLTexture>)t
{
	SWEET_TRACE();
	struct smtl_res *r = self.cmds ? [self textureRes:t] : NULL;
	if (r) {
		smtl_cmd_mipmaps(self.cmds, r);
	}
}
- (void)fillBuffer:(id<MTLBuffer>)b range:(NSRange)r value:(uint8_t)v
{
	SWEET_TRACE();
	if (self.cmds) {
		struct smtl_res *res = [self bufferRes:b];
		if (res && r.length) {
			smtl_cmd_fill_buffer(self.cmds, res, r.location, r.length, v);
		}
		return;
	}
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
	SWEET_LOGN(5, "sweetmtl: compute dispatch: not supported yet, skipped");
}
- (void)dispatchThreads:(MTLSize)g threadsPerThreadgroup:(MTLSize)t
{
	SWEET_TRACE();
	SWEET_LOGN(5, "sweetmtl: compute dispatch: not supported yet, skipped");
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
	/* the children record in turn into the parent's pass (the order they were made in is assumed) */
	SweetMTLRenderEncoder *e = [[SweetMTLRenderEncoder alloc] initWithCommandBuffer:self.commandBuffer];
	e.inParallel = YES;
	e.cmds = self.cmds;
	return e;
}
- (void)endEncoding
{
	SWEET_TRACE();
	if (self.cmds) {
		smtl_cmd_render_end(self.cmds);
	}
	self.cmds = NULL;
}
@end

/* ------------------------------------------------------------------------------- command buffers */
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

static void cb_scheduled(void *user);
static void cb_done(void *user, int status);

@implementation SweetMTLCommandBuffer {
	SweetMTLCommandQueue *_queue;
	BOOL _retained;
	_Atomic MTLCommandBufferStatus _status;
	NSMutableArray *_scheduled, *_completed, *_drawables;
	NSMutableSet *_syncs;
	dispatch_semaphore_t _done, _sched;
	CFTimeInterval _commitTime, _start, _end;
	unsigned _encoders, _number, _gpuStatus;
	struct smtl_cmds *_cmds;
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
		struct smtl_dev *gpu = sweetmtl_gpu();
		if (gpu != NULL) {
			_cmds = smtl_cmds_new(gpu);
		}
	}
	return self;
}
- (void)dealloc
{
	/* never committed */
	if (_cmds != NULL) {
		smtl_cmds_free(_cmds);
	}
}
- (struct smtl_cmds *)cmds
{
	return _cmds;
}
- (void)needsSync:(id)resource
{
	if (_syncs == nil) {
		_syncs = [NSMutableSet set];
	}
	[_syncs addObject:resource];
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
	@synchronized(self) {
		[_completed addObject:[^(id<MTLCommandBuffer> cb) {
			if ([(id)event respondsToSelector:@selector(setSignaledValue:)]) {
				[(id<MTLSharedEvent>)event setSignaledValue:value];
			}
		} copy]];
	}
}
- (void)encodeWaitForEvent:(id<MTLEvent>)event value:(uint64_t)value
{
	SWEET_TRACE();
}
static struct smtl_res *
att_res(id<MTLTexture> t)
{
	return [(id)t isKindOfClass:SweetMTLTexture.class] ? ((SweetMTLTexture *)t).res : NULL;
}
- (BOOL)beginPass:(MTLRenderPassDescriptor *)d
{
	if (_cmds == NULL) {
		return NO;
	}
	struct smtl_pass p;
	memset(&p, 0, sizeof(p));
	for (int i = 0; i < 8; i++) {
		MTLRenderPassColorAttachmentDescriptor *c = d.colorAttachments[i];
		if (c.texture == nil) {
			continue;
		}
		p.color[i] = (struct smtl_attachment){
			.tex = att_res(c.texture),
			.resolve = att_res(c.resolveTexture),
			.level = (unsigned)c.level,
			.slice = (unsigned)(c.slice + c.depthPlane),
			.resolve_level = (unsigned)c.resolveLevel,
			.resolve_slice = (unsigned)(c.resolveSlice + c.resolveDepthPlane),
			.load = (unsigned)c.loadAction,
			.store = (unsigned)c.storeAction,
			.clear = {c.clearColor.red, c.clearColor.green, c.clearColor.blue, c.clearColor.alpha},
		};
	}
	MTLRenderPassDepthAttachmentDescriptor *z = d.depthAttachment;
	if (z.texture != nil) {
		p.depth = (struct smtl_attachment){
			.tex = att_res(z.texture),
			.level = (unsigned)z.level,
			.slice = (unsigned)z.slice,
			.load = (unsigned)z.loadAction,
			.store = (unsigned)z.storeAction,
		};
		p.clear_depth = z.clearDepth;
	}
	MTLRenderPassStencilAttachmentDescriptor *st = d.stencilAttachment;
	if (st.texture != nil) {
		p.stencil = (struct smtl_attachment){
			.tex = att_res(st.texture),
			.level = (unsigned)st.level,
			.slice = (unsigned)st.slice,
			.load = (unsigned)st.loadAction,
			.store = (unsigned)st.storeAction,
		};
		p.clear_stencil = st.clearStencil;
	}
	smtl_cmd_render_begin(_cmds, &p);
	return YES;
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
	[self beginPass:d];
	return [[SweetMTLRenderEncoder alloc] initWithCommandBuffer:self];
}
- (id<MTLParallelRenderCommandEncoder>)parallelRenderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)d
{
	SWEET_TRACE();
	_encoders++;
	[self beginPass:d];
	return [[SweetMTLParallelEncoder alloc] initWithCommandBuffer:self];
}
- (id<MTLBlitCommandEncoder>)blitCommandEncoder
{
	SWEET_TRACE();
	_encoders++;
	return [[SweetMTLBlitEncoder alloc] initWithCommandBuffer:self];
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
	return [[SweetMTLComputeEncoder alloc] initWithCommandBuffer:self];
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
- (void)runScheduled
{
	_start = CACurrentMediaTime();
	_status = MTLCommandBufferStatusScheduled;
	NSArray *sched;
	@synchronized(self) {
		sched = [_scheduled copy];
	}
	for (MTLCommandBufferHandler h in sched) {
		h(self);
	}
	dispatch_semaphore_signal(_sched);
}
- (void)runCompleted:(int)status
{
	for (id<MTLDrawable> d in _drawables) {
		[d present];
	}
	_end = CACurrentMediaTime();
	_status = MTLCommandBufferStatusCompleted;
	NSArray *done;
	@synchronized(self) {
		done = [_completed copy];
	}
	for (MTLCommandBufferHandler h in done) {
		h(self);
	}
	dispatch_semaphore_signal(_done);
	if (_number < 8 || (_number & (_number - 1)) == 0 || status != 0) {
		sweetmtl_log("sweetmtl: command buffer %u done%s: %.1f ms after commit", _number, status ? " WITH AN ERROR" : "",
			     (_end - _commitTime) * 1000);
	}
}
- (void)commit
{
	SWEET_TRACE();
	static _Atomic unsigned commits;
	unsigned n = atomic_fetch_add(&commits, 1);
	_number = n;
	if (n < 5 || (n & (n - 1)) == 0) {
		sweetmtl_log("sweetmtl: commit %u (%u encoders, %u draws, %lu drawables)", n, _encoders, _draws, (unsigned long)_drawables.count);
	}
	_status = MTLCommandBufferStatusCommitted;
	_commitTime = CACurrentMediaTime();
	if (_cmds != NULL) {
		for (id r in _syncs) {
			[r syncToGPU];
		}
		_syncs = nil;
		struct smtl_cmds *c = _cmds;
		_cmds = NULL;
		/* the queue's threads hold this command buffer until it completed (cb_done) */
		smtl_cmds_commit(c, cb_scheduled, cb_done, (__bridge_retained void *)self);
		return;
	}
	/* stage 1: nothing runs, everything completes at once */
	dispatch_async(_queue.completionQueue, ^{
		[self runScheduled];
		[self runCompleted:0];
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

static void
cb_scheduled(void *user)
{
	@autoreleasepool {
		[(__bridge SweetMTLCommandBuffer *)user runScheduled];
	}
}

static void
cb_done(void *user, int status)
{
	@autoreleasepool {
		SweetMTLCommandBuffer *cb = (__bridge_transfer SweetMTLCommandBuffer *)user;
		[cb runCompleted:status];
	}
}
