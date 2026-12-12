/* SweetMetal: buffers, textures, samplers, depth/stencil states, fences, events (stage 1: CPU memory). */
#import "sweetmtl.h"
#include <mach/mach.h>

/* ------------------------------------------------------------------------------------ buffer */
@implementation SweetMTLBuffer {
	void *_mem;
	NSUInteger _length, _vmsize;
	MTLResourceOptions _options;
	void (^_dealloc)(void *, NSUInteger);
	BOOL _owned;
}

- (instancetype)initWithDevice:(id<MTLDevice>)device length:(NSUInteger)length options:(MTLResourceOptions)options
			 bytes:(void *)bytes deallocator:(void (^)(void *, NSUInteger))dealloc
{
	if ((self = [super initWithDevice:device])) {
		_length = length;
		_options = options;
		if (bytes != NULL) {
			_mem = bytes;
			_dealloc = dealloc;
		} else {
			vm_address_t a = 0;
			_vmsize = MAX((length + 16383) & ~(NSUInteger)16383, 16384);
			if (vm_allocate(mach_task_self(), &a, _vmsize, VM_FLAGS_ANYWHERE) != KERN_SUCCESS) {
				sweetmtl_log("sweetmtl: buffer of %lu bytes: out of memory", (unsigned long)length);
				return nil;
			}
			_mem = (void *)a;
			_owned = YES;
		}
	}
	return self;
}
- (void)dealloc
{
	if (_owned) {
		vm_deallocate(mach_task_self(), (vm_address_t)_mem, _vmsize);
	} else if (_dealloc != nil) {
		_dealloc(_mem, _length);
	}
}
- (void *)contents
{
	return _mem;
}
- (NSUInteger)length
{
	return _length;
}
- (NSUInteger)allocatedSize
{
	return _owned ? _vmsize : _length;
}
- (MTLResourceOptions)resourceOptions
{
	return _options;
}
- (MTLStorageMode)storageMode
{
	return (MTLStorageMode)((_options & MTLResourceStorageModeMask) >> MTLResourceStorageModeShift);
}
- (MTLCPUCacheMode)cpuCacheMode
{
	return (MTLCPUCacheMode)(_options & MTLResourceCPUCacheModeMask);
}
- (MTLHazardTrackingMode)hazardTrackingMode
{
	return (MTLHazardTrackingMode)((_options & MTLResourceHazardTrackingModeMask) >> MTLResourceHazardTrackingModeShift);
}
- (uint64_t)gpuAddress
{
	SWEET_TRACE();
	return (uint64_t)_mem;
}
- (void)didModifyRange:(NSRange)range
{
}
- (MTLPurgeableState)setPurgeableState:(MTLPurgeableState)state
{
	SWEET_TRACE();
	return MTLPurgeableStateNonVolatile;
}
- (BOOL)isPurgeable
{
	return NO;
}
- (id<MTLHeap>)heap
{
	return nil;
}
- (NSUInteger)heapOffset
{
	return 0;
}
- (BOOL)isAliasable
{
	return NO;
}
- (void)makeAliasable
{
}
- (void)addDebugMarker:(NSString *)marker range:(NSRange)range
{
}
- (void)removeAllDebugMarkers
{
}
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)d offset:(NSUInteger)offset bytesPerRow:(NSUInteger)bpr
{
	SWEET_TRACE();
	return [[SweetMTLTexture alloc] initWithDevice:self.device descriptor:d iosurface:NULL plane:0 buffer:self offset:offset bytesPerRow:bpr];
}
@end

/* ------------------------------------------------------------------------------------ texture */
@implementation SweetMTLTexture {
	MTLTextureType _type;
	MTLPixelFormat _format;
	NSUInteger _width, _height, _depth, _levels, _samples, _array;
	MTLTextureUsage _usage;
	MTLResourceOptions _options;
	MTLTextureSwizzleChannels _swizzle;
	BOOL _allowGPUOpt;
	IOSurfaceRef _surface;
	NSUInteger _plane;
	SweetMTLBuffer *_buffer;
	NSUInteger _bufferOffset, _bufferBytesPerRow;
	id<MTLTexture> _parent;
	uint8_t *_mem; /* level 0, slice 0 when no surface or buffer backs it */
	NSUInteger _rowBytes;
}

- (instancetype)initWithDevice:(id<MTLDevice>)device descriptor:(MTLTextureDescriptor *)d iosurface:(IOSurfaceRef)s
			 plane:(NSUInteger)plane buffer:(SweetMTLBuffer *)buffer offset:(NSUInteger)offset
		   bytesPerRow:(NSUInteger)bpr
{
	if ((self = [super initWithDevice:device])) {
		_type = d.textureType;
		_format = d.pixelFormat;
		_width = d.width;
		_height = d.height;
		_depth = d.depth;
		_levels = d.mipmapLevelCount;
		_samples = d.sampleCount;
		_array = d.arrayLength;
		_usage = d.usage;
		_options = d.resourceOptions;
		_swizzle = d.swizzle;
		_allowGPUOpt = d.allowGPUOptimizedContents;
		_plane = plane;
		_buffer = buffer;
		_bufferOffset = offset;
		_bufferBytesPerRow = bpr;
		if (s != NULL) {
			_surface = (IOSurfaceRef)CFRetain(s);
		}
		uint32_t bw, bh, b = sweetmtl_format_bytes(_format, &bw, &bh);
		_rowBytes = ((_width + bw - 1) / bw) * b;
		/* CPU copy only for textures the CPU can reach (shared storage, one sample) */
		if (s == NULL && buffer == nil && _samples <= 1 && d.storageMode == MTLStorageModeShared && _width * _height < (64u << 20)) {
			_mem = calloc(((_height + bh - 1) / bh) * MAX(_depth, 1), _rowBytes);
		}
		if (s != NULL) {
			SWEET_LOGN(40, "sweetmtl: texture %lux%lu %s on IOSurface %#x (%zux%zu %.4s plane %lu) usage %#lx", (unsigned long)_width,
				   (unsigned long)_height, sweetmtl_format_name(_format), IOSurfaceGetID(s), IOSurfaceGetWidth(s),
				   IOSurfaceGetHeight(s), (const char *)&(uint32_t){OSSwapHostToBigInt32(IOSurfaceGetPixelFormat(s))},
				   (unsigned long)plane, (unsigned long)_usage);
		} else {
			SWEET_LOGN(200, "sweetmtl: texture type %lu %lux%lux%lu %s levels %lu samples %lu array %lu usage %#lx storage %lu%s",
				   (unsigned long)_type, (unsigned long)_width, (unsigned long)_height, (unsigned long)_depth,
				   sweetmtl_format_name(_format), (unsigned long)_levels, (unsigned long)_samples, (unsigned long)_array,
				   (unsigned long)_usage, (unsigned long)d.storageMode, buffer ? " (from a buffer)" : "");
		}
	}
	return self;
}
- (void)dealloc
{
	if (_surface != NULL) {
		CFRelease(_surface);
	}
	free(_mem);
}
- (MTLTextureType)textureType
{
	return _type;
}
- (MTLPixelFormat)pixelFormat
{
	return _format;
}
- (NSUInteger)width
{
	return _width;
}
- (NSUInteger)height
{
	return _height;
}
- (NSUInteger)depth
{
	return _depth;
}
- (NSUInteger)mipmapLevelCount
{
	return _levels;
}
- (NSUInteger)sampleCount
{
	return _samples;
}
- (NSUInteger)arrayLength
{
	return _array;
}
- (MTLTextureUsage)usage
{
	return _usage;
}
- (MTLResourceOptions)resourceOptions
{
	return _options;
}
- (MTLStorageMode)storageMode
{
	return (MTLStorageMode)((_options & MTLResourceStorageModeMask) >> MTLResourceStorageModeShift);
}
- (MTLCPUCacheMode)cpuCacheMode
{
	return (MTLCPUCacheMode)(_options & MTLResourceCPUCacheModeMask);
}
- (MTLHazardTrackingMode)hazardTrackingMode
{
	return (MTLHazardTrackingMode)((_options & MTLResourceHazardTrackingModeMask) >> MTLResourceHazardTrackingModeShift);
}
- (MTLTextureSwizzleChannels)swizzle
{
	return _swizzle;
}
- (BOOL)allowGPUOptimizedContents
{
	return _allowGPUOpt;
}
- (BOOL)isFramebufferOnly
{
	return NO;
}
- (BOOL)isShareable
{
	return NO;
}
- (BOOL)isSparse
{
	return NO;
}
- (BOOL)isAliasable
{
	return NO;
}
- (void)makeAliasable
{
}
- (NSUInteger)allocatedSize
{
	return _rowBytes * _height;
}
- (IOSurfaceRef)iosurface
{
	return _surface;
}
- (NSUInteger)iosurfacePlane
{
	return _plane;
}
- (id<MTLBuffer>)buffer
{
	return _buffer;
}
- (NSUInteger)bufferOffset
{
	return _bufferOffset;
}
- (NSUInteger)bufferBytesPerRow
{
	return _bufferBytesPerRow;
}
- (id<MTLTexture>)parentTexture
{
	return _parent;
}
- (NSUInteger)parentRelativeLevel
{
	return 0;
}
- (NSUInteger)parentRelativeSlice
{
	return 0;
}
- (id<MTLHeap>)heap
{
	return nil;
}
- (NSUInteger)heapOffset
{
	return 0;
}
- (MTLPurgeableState)setPurgeableState:(MTLPurgeableState)state
{
	return MTLPurgeableStateNonVolatile;
}
- (MTLResourceID)gpuResourceID
{
	SWEET_TRACE();
	return (MTLResourceID){(uint64_t)(uintptr_t)self};
}

/* CPU access: level 0, slice 0 of our own memory, or the IOSurface's base plane; else logged */
- (uint8_t *)cpuBase:(NSUInteger *)rowBytes lock:(BOOL)lock
{
	if (_surface != NULL) {
		if (lock) {
			IOSurfaceLock(_surface, 0, NULL);
		}
		*rowBytes = IOSurfaceGetBytesPerRowOfPlane(_surface, _plane);
		return IOSurfaceGetBaseAddressOfPlane(_surface, _plane);
	}
	if (_buffer != nil) {
		*rowBytes = _bufferBytesPerRow;
		return (uint8_t *)_buffer.contents + _bufferOffset;
	}
	*rowBytes = _rowBytes;
	return _mem;
}
- (void)copyRegion:(MTLRegion)r level:(NSUInteger)level slice:(NSUInteger)slice bytes:(void *)bytes bytesPerRow:(NSUInteger)bpr
	    toTexture:(BOOL)write
{
	if (level != 0 || slice != 0 || r.size.depth > 1) {
		SWEET_LOGN(10, "sweetmtl: texture %s level %lu slice %lu: not copied (stage 1)", write ? "upload" : "read",
			   (unsigned long)level, (unsigned long)slice);
		return;
	}
	uint32_t bw, bh, b = sweetmtl_format_bytes(_format, &bw, &bh);
	NSUInteger rb = 0;
	uint8_t *base = [self cpuBase:&rb lock:YES];
	if (base != NULL) {
		NSUInteger rows = (r.size.height + bh - 1) / bh, len = ((r.size.width + bw - 1) / bw) * b;
		for (NSUInteger y = 0; y < rows; y++) {
			uint8_t *t = base + (r.origin.y / bh + y) * rb + (r.origin.x / bw) * b;
			uint8_t *u = (uint8_t *)bytes + y * bpr;
			if (write) {
				memcpy(t, u, len);
			} else {
				memcpy(u, t, len);
			}
		}
	}
	if (_surface != NULL) {
		IOSurfaceUnlock(_surface, 0, NULL);
	}
}
- (void)replaceRegion:(MTLRegion)region mipmapLevel:(NSUInteger)level withBytes:(const void *)bytes bytesPerRow:(NSUInteger)bpr
{
	SWEET_TRACE();
	[self copyRegion:region level:level slice:0 bytes:(void *)bytes bytesPerRow:bpr toTexture:YES];
}
- (void)replaceRegion:(MTLRegion)region
	  mipmapLevel:(NSUInteger)level
		slice:(NSUInteger)slice
	    withBytes:(const void *)bytes
	  bytesPerRow:(NSUInteger)bpr
	bytesPerImage:(NSUInteger)bpi
{
	SWEET_TRACE();
	[self copyRegion:region level:level slice:slice bytes:(void *)bytes bytesPerRow:bpr toTexture:YES];
}
- (void)getBytes:(void *)bytes bytesPerRow:(NSUInteger)bpr fromRegion:(MTLRegion)region mipmapLevel:(NSUInteger)level
{
	SWEET_TRACE();
	[self copyRegion:region level:level slice:0 bytes:bytes bytesPerRow:bpr toTexture:NO];
}
- (void)getBytes:(void *)bytes
      bytesPerRow:(NSUInteger)bpr
    bytesPerImage:(NSUInteger)bpi
       fromRegion:(MTLRegion)region
      mipmapLevel:(NSUInteger)level
	    slice:(NSUInteger)slice
{
	SWEET_TRACE();
	[self copyRegion:region level:level slice:slice bytes:bytes bytesPerRow:bpr toTexture:NO];
}
- (id<MTLTexture>)newTextureViewWithPixelFormat:(MTLPixelFormat)f
{
	SWEET_TRACE();
	return [self newTextureViewWithPixelFormat:f textureType:_type levels:NSMakeRange(0, _levels) slices:NSMakeRange(0, _array)];
}
- (id<MTLTexture>)newTextureViewWithPixelFormat:(MTLPixelFormat)f textureType:(MTLTextureType)t levels:(NSRange)levels slices:(NSRange)slices
{
	SWEET_TRACE();
	MTLTextureDescriptor *d = [MTLTextureDescriptor new];
	d.textureType = t;
	d.pixelFormat = f;
	d.width = _width;
	d.height = _height;
	d.depth = _depth;
	d.mipmapLevelCount = MAX(levels.length, 1);
	d.arrayLength = MAX(slices.length, 1);
	d.usage = _usage;
	SweetMTLTexture *v = [[SweetMTLTexture alloc] initWithDevice:self.device descriptor:d iosurface:_surface plane:_plane
								 buffer:_buffer offset:_bufferOffset bytesPerRow:_bufferBytesPerRow];
	if (v != nil) {
		v->_parent = self;
	}
	return v;
}
- (id<MTLTexture>)newTextureViewWithPixelFormat:(MTLPixelFormat)f
				    textureType:(MTLTextureType)t
					 levels:(NSRange)levels
					 slices:(NSRange)slices
					swizzle:(MTLTextureSwizzleChannels)swizzle
{
	SWEET_TRACE();
	SweetMTLTexture *v = (SweetMTLTexture *)[self newTextureViewWithPixelFormat:f textureType:t levels:levels slices:slices];
	if (v != nil) {
		v->_swizzle = swizzle;
	}
	return v;
}
@end

/* ------------------------------------------------------------------------------------ states */
@implementation SweetMTLSamplerState
- (instancetype)initWithDevice:(id<MTLDevice>)device descriptor:(MTLSamplerDescriptor *)d
{
	if ((self = [super initWithDevice:device])) {
		self.label = d.label;
		SWEET_LOGN(30, "sweetmtl: sampler min %lu mag %lu mip %lu address %lu/%lu/%lu aniso %lu compare %lu lod %.1f-%.1f",
			   (unsigned long)d.minFilter, (unsigned long)d.magFilter, (unsigned long)d.mipFilter,
			   (unsigned long)d.sAddressMode, (unsigned long)d.tAddressMode, (unsigned long)d.rAddressMode,
			   (unsigned long)d.maxAnisotropy, (unsigned long)d.compareFunction, d.lodMinClamp, d.lodMaxClamp);
	}
	return self;
}
- (MTLResourceID)gpuResourceID
{
	return (MTLResourceID){(uint64_t)(uintptr_t)self};
}
@end

@implementation SweetMTLDepthStencilState
- (instancetype)initWithDevice:(id<MTLDevice>)device descriptor:(MTLDepthStencilDescriptor *)d
{
	if ((self = [super initWithDevice:device])) {
		self.label = d.label;
		SWEET_LOGN(30, "sweetmtl: depth/stencil compare %lu write %d stencil front %d back %d", (unsigned long)d.depthCompareFunction,
			   d.depthWriteEnabled, d.frontFaceStencil != nil, d.backFaceStencil != nil);
	}
	return self;
}
@end

@implementation SweetMTLFence
@end

@implementation SweetMTLEvent {
	_Atomic uint64_t _value;
}
- (uint64_t)signaledValue
{
	return _value;
}
- (void)setSignaledValue:(uint64_t)v
{
	SWEET_TRACE();
	_value = v;
}
- (void)notifyListener:(MTLSharedEventListener *)listener atValue:(uint64_t)value block:(MTLSharedEventNotificationBlock)block
{
	SWEET_TRACE();
	/* stage 1: GPU work "finishes" at commit, so signal values are reached at once */
	dispatch_async(listener.dispatchQueue, ^{
		block(self, value);
	});
}
- (MTLSharedEventHandle *)newSharedEventHandle
{
	SWEET_TRACE();
	return nil;
}
@end
