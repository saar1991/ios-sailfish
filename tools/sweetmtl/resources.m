/* SweetMetal: buffers, textures, samplers, depth/stencil states, fences, events (stage 1: CPU memory). */
#import "sweetmtl.h"
#include <mach/mach.h>

/* ------------------------------------------------------------------------------------ buffer */
@implementation SweetMTLBuffer {
	void *_mem; /* what -contents gives: the GPU buffer's CPU mapping, the app's memory (no copy), or ours (stage 1) */
	NSUInteger _length, _vmsize;
	MTLResourceOptions _options;
	void (^_dealloc)(void *, NSUInteger);
	BOOL _owned;
	struct smtl_res *_res;
	void *_app; /* no copy: the app's memory, copied into _res at each commit that uses the buffer */
}

- (instancetype)initWithDevice:(id<MTLDevice>)device length:(NSUInteger)length options:(MTLResourceOptions)options
			 bytes:(void *)bytes deallocator:(void (^)(void *, NSUInteger))dealloc
{
	if ((self = [super initWithDevice:device])) {
		_length = length;
		_options = options;
		struct smtl_dev *gpu = sweetmtl_gpu();
		if (gpu != NULL) {
			_res = smtl_buffer_new(gpu, MAX(length, 16));
			if (_res == NULL || smtl_res_cpu(_res) == NULL) {
				sweetmtl_log("sweetmtl: buffer of %lu bytes: no GPU memory", (unsigned long)length);
				smtl_res_unref(_res);
				_res = NULL;
				return nil;
			}
			if (bytes != NULL) {
				_app = bytes;
				_mem = bytes;
				_dealloc = dealloc;
				memcpy(smtl_res_cpu(_res), bytes, length);
			} else {
				_mem = smtl_res_cpu(_res);
			}
		} else if (bytes != NULL) {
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
	smtl_res_unref(_res);
	if (_owned) {
		vm_deallocate(mach_task_self(), (vm_address_t)_mem, _vmsize);
	} else if (_dealloc != nil) {
		_dealloc(_mem, _length);
	}
}
- (struct smtl_res *)res
{
	return _res;
}
- (BOOL)noCopy
{
	return _res != NULL && _app != NULL;
}
- (void)syncToGPU
{
	if (_res != NULL && _app != NULL) {
		memcpy(smtl_res_cpu(_res), _app, _length);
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
	return _res ? smtl_res_size(_res) : _owned ? _vmsize : _length;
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
	return _res ? smtl_res_gpu(_res) : (uint64_t)_mem;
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
static unsigned
swizzle_packed(MTLTextureSwizzleChannels sw)
{
	if (sw.red == MTLTextureSwizzleRed && sw.green == MTLTextureSwizzleGreen && sw.blue == MTLTextureSwizzleBlue &&
	    sw.alpha == MTLTextureSwizzleAlpha) {
		return 0;
	}
	return (unsigned)sw.red | (unsigned)sw.green << 8 | (unsigned)sw.blue << 16 | (unsigned)sw.alpha << 24;
}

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
	NSUInteger _parentLevel, _parentSlice;
	uint8_t *_mem; /* stage 1: level 0, slice 0 when no surface or buffer backs it */
	NSUInteger _rowBytes;
	struct smtl_res *_res;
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
		struct smtl_dev *gpu = sweetmtl_gpu();
		if (gpu != NULL) {
			struct smtl_tex_desc td = {
				.type = (unsigned)_type,
				.format = (unsigned)_format,
				.width = (unsigned)_width,
				.height = (unsigned)_height,
				.depth = (unsigned)_depth,
				.levels = (unsigned)_levels,
				.array = (unsigned)_array,
				.samples = (unsigned)_samples,
				.usage = (unsigned)_usage,
				.memoryless = d.storageMode == MTLStorageModeMemoryless,
			};
			_res = s != NULL ? smtl_texture_iosurface(gpu, &td, (void *)s, (unsigned)plane) : smtl_texture_new(gpu, &td);
			unsigned sw = swizzle_packed(_swizzle);
			if (_res != NULL && sw != 0) {
				struct smtl_res *v = smtl_texture_view(_res, (unsigned)_format, sw);
				smtl_res_unref(_res);
				_res = v;
			}
			if (_res == NULL) {
				SWEET_LOGN(20, "sweetmtl: texture %lux%lu %s: no GPU texture (its draws will miss it)", (unsigned long)_width,
					   (unsigned long)_height, sweetmtl_format_name(_format));
			}
		} else if (s == NULL && buffer == nil && _samples <= 1 && d.storageMode == MTLStorageModeShared &&
			   _width * _height < (64u << 20)) {
			/* stage 1: a CPU copy for textures the CPU can reach (shared storage, one sample) */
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
		if (buffer != nil && _res != NULL) {
			[self syncToGPU];
		}
	}
	return self;
}

/* a view: the parent's memory, another format, type or swizzle (levels and slices: the parent's, logged) */
- (instancetype)initViewOf:(SweetMTLTexture *)p
		    format:(MTLPixelFormat)f
		      type:(MTLTextureType)t
		    levels:(NSRange)levels
		    slices:(NSRange)slices
		   swizzle:(MTLTextureSwizzleChannels)sw
{
	if ((self = [super initWithDevice:p.device])) {
		_type = t;
		_format = f;
		_width = p->_width;
		_height = p->_height;
		_depth = p->_depth;
		_levels = MAX(levels.length, 1);
		_samples = p->_samples;
		_array = MAX(slices.length, 1);
		_usage = p->_usage;
		_options = p->_options;
		_swizzle = sw;
		_allowGPUOpt = p->_allowGPUOpt;
		_surface = p->_surface ? (IOSurfaceRef)CFRetain(p->_surface) : NULL;
		_plane = p->_plane;
		_buffer = p->_buffer;
		_bufferOffset = p->_bufferOffset;
		_bufferBytesPerRow = p->_bufferBytesPerRow;
		_parent = p;
		_parentLevel = levels.location;
		_parentSlice = slices.location;
		_rowBytes = p->_rowBytes;
		if (p->_res != NULL) {
			_res = smtl_texture_view(p->_res, (unsigned)f, swizzle_packed(sw));
		}
		if (levels.location != 0 || slices.location != 0 || levels.length < p->_levels || slices.length < p->_array) {
			SWEET_LOGN(10, "sweetmtl: texture view of levels %lu+%lu slices %lu+%lu: the whole texture is used",
				   (unsigned long)levels.location, (unsigned long)levels.length, (unsigned long)slices.location,
				   (unsigned long)slices.length);
		}
	}
	return self;
}

- (void)dealloc
{
	smtl_res_unref(_res);
	if (_surface != NULL) {
		CFRelease(_surface);
	}
	free(_mem);
}
- (struct smtl_res *)res
{
	return _res;
}
- (BOOL)fromBuffer
{
	return _res != NULL && _buffer != nil && _parent == nil;
}
- (void)syncToGPU
{
	struct smtl_dev *gpu = sweetmtl_gpu();
	if (gpu != NULL && _res != NULL && _buffer != nil) {
		smtl_texture_write(gpu, _res, 0, 0, 0, 0, 0, (unsigned)_width, (unsigned)_height, 1,
				   (const uint8_t *)_buffer.contents + _bufferOffset, _bufferBytesPerRow, 0);
	}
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
	return _parentLevel;
}
- (NSUInteger)parentRelativeSlice
{
	return _parentSlice;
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
	[self copyRegion:r level:level slice:slice bytes:bytes bytesPerRow:bpr bytesPerImage:0 toTexture:write];
}
- (void)copyRegion:(MTLRegion)r
	     level:(NSUInteger)level
	     slice:(NSUInteger)slice
	     bytes:(void *)bytes
       bytesPerRow:(NSUInteger)bpr
     bytesPerImage:(NSUInteger)bpi
	 toTexture:(BOOL)write
{
	struct smtl_dev *gpu = sweetmtl_gpu();
	if (gpu != NULL) {
		if (_res == NULL) {
			SWEET_LOGN(10, "sweetmtl: texture %s of a %s texture without a GPU texture: skipped", write ? "upload" : "read",
				   sweetmtl_format_name(_format));
			return;
		}
		if (write) {
			smtl_texture_write(gpu, _res, (unsigned)(level + _parentLevel), (unsigned)(slice + _parentSlice), (unsigned)r.origin.x,
					   (unsigned)r.origin.y, (unsigned)r.origin.z, (unsigned)r.size.width, (unsigned)r.size.height,
					   (unsigned)MAX(r.size.depth, 1), bytes, bpr, bpi);
		} else {
			smtl_texture_read(gpu, _res, (unsigned)(level + _parentLevel), (unsigned)(slice + _parentSlice), (unsigned)r.origin.x,
					  (unsigned)r.origin.y, (unsigned)r.size.width, (unsigned)r.size.height, bytes, bpr);
		}
		return;
	}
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
	[self copyRegion:region level:level slice:slice bytes:(void *)bytes bytesPerRow:bpr bytesPerImage:bpi toTexture:YES];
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
	return [[SweetMTLTexture alloc] initViewOf:self format:f type:_type levels:NSMakeRange(0, _levels) slices:NSMakeRange(0, _array)
					   swizzle:_swizzle];
}
- (id<MTLTexture>)newTextureViewWithPixelFormat:(MTLPixelFormat)f textureType:(MTLTextureType)t levels:(NSRange)levels slices:(NSRange)slices
{
	SWEET_TRACE();
	return [[SweetMTLTexture alloc] initViewOf:self format:f type:t levels:levels slices:slices swizzle:_swizzle];
}
- (id<MTLTexture>)newTextureViewWithPixelFormat:(MTLPixelFormat)f
				    textureType:(MTLTextureType)t
					 levels:(NSRange)levels
					 slices:(NSRange)slices
					swizzle:(MTLTextureSwizzleChannels)swizzle
{
	SWEET_TRACE();
	return [[SweetMTLTexture alloc] initViewOf:self format:f type:t levels:levels slices:slices swizzle:swizzle];
}
@end

/* ------------------------------------------------------------------------------------ states */
@implementation SweetMTLSamplerState {
	struct smtl_smp *_smp;
}
- (instancetype)initWithDevice:(id<MTLDevice>)device descriptor:(MTLSamplerDescriptor *)d
{
	if ((self = [super initWithDevice:device])) {
		self.label = d.label;
		SWEET_LOGN(30, "sweetmtl: sampler min %lu mag %lu mip %lu address %lu/%lu/%lu aniso %lu compare %lu lod %.1f-%.1f",
			   (unsigned long)d.minFilter, (unsigned long)d.magFilter, (unsigned long)d.mipFilter,
			   (unsigned long)d.sAddressMode, (unsigned long)d.tAddressMode, (unsigned long)d.rAddressMode,
			   (unsigned long)d.maxAnisotropy, (unsigned long)d.compareFunction, d.lodMinClamp, d.lodMaxClamp);
		struct smtl_dev *gpu = sweetmtl_gpu();
		if (gpu != NULL) {
			struct smtl_sampler_desc sd = {
				.min = (unsigned)d.minFilter,
				.mag = (unsigned)d.magFilter,
				.mip = (unsigned)d.mipFilter,
				.s = (unsigned)d.sAddressMode,
				.t = (unsigned)d.tAddressMode,
				.r = (unsigned)d.rAddressMode,
				.aniso = (unsigned)d.maxAnisotropy,
				.compare = (unsigned)d.compareFunction,
				/* Never (the default): no comparison; sample_compare uses the sampler's function */
				.has_compare = d.compareFunction != MTLCompareFunctionNever,
				.lod_min = d.lodMinClamp,
				.lod_max = d.lodMaxClamp,
				.border = (unsigned)d.borderColor,
				.normalized = d.normalizedCoordinates,
			};
			_smp = smtl_sampler_new(gpu, &sd);
		}
	}
	return self;
}
- (struct smtl_smp *)smp
{
	return _smp;
}
- (void)dealloc
{
	smtl_sampler_free(_smp);
}
- (MTLResourceID)gpuResourceID
{
	return (MTLResourceID){(uint64_t)(uintptr_t)self};
}
@end

static struct smtl_stencil_desc
stencil_desc(MTLStencilDescriptor *s)
{
	if (s == nil) {
		return (struct smtl_stencil_desc){.func = MTLCompareFunctionAlways, .read_mask = 0xff, .write_mask = 0};
	}
	return (struct smtl_stencil_desc){
		.func = (unsigned)s.stencilCompareFunction,
		.fail = (unsigned)s.stencilFailureOperation,
		.zfail = (unsigned)s.depthFailureOperation,
		.pass = (unsigned)s.depthStencilPassOperation,
		.read_mask = s.readMask,
		.write_mask = s.writeMask,
	};
}

@implementation SweetMTLDepthStencilState {
	struct smtl_dsa *_dsa;
}
- (instancetype)initWithDevice:(id<MTLDevice>)device descriptor:(MTLDepthStencilDescriptor *)d
{
	if ((self = [super initWithDevice:device])) {
		self.label = d.label;
		SWEET_LOGN(30, "sweetmtl: depth/stencil compare %lu write %d stencil front %d back %d", (unsigned long)d.depthCompareFunction,
			   d.depthWriteEnabled, d.frontFaceStencil != nil, d.backFaceStencil != nil);
		struct smtl_dev *gpu = sweetmtl_gpu();
		if (gpu != NULL) {
			struct smtl_dsa_desc dd = {
				.depth_func = (unsigned)d.depthCompareFunction,
				.depth_write = d.depthWriteEnabled,
				.stencil = d.frontFaceStencil != nil || d.backFaceStencil != nil,
				.front = stencil_desc(d.frontFaceStencil),
				.back = stencil_desc(d.backFaceStencil),
			};
			_dsa = smtl_dsa_new(gpu, &dd);
		}
	}
	return self;
}
- (struct smtl_dsa *)dsa
{
	return _dsa;
}
- (void)dealloc
{
	smtl_dsa_free(_dsa);
}
@end

@implementation SweetMTLFence
@end

/* events: values signalled by command buffers at completion (encodeSignalEvent) or by the app */
@implementation SweetMTLEvent {
	_Atomic uint64_t _value;
	NSMutableArray *_waiters; /* @[@(value), listener, block] */
}
- (uint64_t)signaledValue
{
	return _value;
}
- (void)setSignaledValue:(uint64_t)v
{
	SWEET_TRACE();
	_value = v;
	NSMutableArray *fire = [NSMutableArray array];
	@synchronized(self) {
		for (NSUInteger i = 0; i < _waiters.count;) {
			NSArray *w = _waiters[i];
			if ([w[0] unsignedLongLongValue] <= v) {
				[fire addObject:w];
				[_waiters removeObjectAtIndex:i];
			} else {
				i++;
			}
		}
	}
	for (NSArray *w in fire) {
		MTLSharedEventListener *l = w[1];
		MTLSharedEventNotificationBlock block = w[2];
		uint64_t at = [w[0] unsignedLongLongValue];
		dispatch_async(l.dispatchQueue, ^{
			block(self, at);
		});
	}
}
- (void)notifyListener:(MTLSharedEventListener *)listener atValue:(uint64_t)value block:(MTLSharedEventNotificationBlock)block
{
	SWEET_TRACE();
	BOOL now = NO;
	@synchronized(self) {
		if (_value >= value || sweetmtl_gpu() == NULL) {
			now = YES;
		} else {
			if (_waiters == nil) {
				_waiters = [NSMutableArray array];
			}
			[_waiters addObject:@[ @(value), listener, [block copy] ]];
		}
	}
	if (now) {
		dispatch_async(listener.dispatchQueue, ^{
			block(self, value);
		});
	}
}
- (MTLSharedEventHandle *)newSharedEventHandle
{
	SWEET_TRACE();
	return nil;
}
@end
