/* SweetMetal: logging, the forwarding logger every object inherits, pixel formats. */
#import "sweetmtl.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <unistd.h>

void
sweetmtl_log(const char *fmt, ...)
{
	static int fd = -1, to_stderr = -1;
	if (fd < 0) {
		fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
	}
	if (to_stderr < 0) {
		const char *e = getenv("SWEETMTL_STDERR");
		to_stderr = (e != NULL && e[0] == '1') || strcmp(getprogname(), "sweetmtl-test") == 0;
	}
	char line[240];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(line, sizeof(line) - 1, fmt, ap);
	va_end(ap);
	if (n < 0) {
		return;
	}
	if (n > (int)sizeof(line) - 2) {
		n = sizeof(line) - 2;
	}
	line[n++] = '\n';
	(void)write(fd, line, n);
	if (to_stderr) {
		(void)write(2, line, n);
	}
}

NSError *
sweetmtl_error(NSString *domain, NSInteger code, NSString *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	NSString *msg = [[NSString alloc] initWithFormat:fmt arguments:ap];
	va_end(ap);
	sweetmtl_log("sweetmtl: error %s", msg.UTF8String);
	return [NSError errorWithDomain:domain code:code userInfo:@{NSLocalizedDescriptionKey : msg}];
}

/* types of a protocol method the class (or a superclass) conforms to, from Metal's own protocol objects */
static const char *
proto_types(Protocol *p, SEL sel, int depth)
{
	if (p == NULL || depth > 8) {
		return NULL;
	}
	Protocol *canon = objc_getProtocol(protocol_getName(p));
	if (canon != NULL) {
		p = canon;
	}
	for (int req = 1; req >= 0; req--) {
		struct objc_method_description d = protocol_getMethodDescription(p, sel, req, YES);
		if (d.name != NULL && d.types != NULL) {
			return d.types;
		}
	}
	unsigned n = 0;
	Protocol *__unsafe_unretained *inh = protocol_copyProtocolList(p, &n);
	const char *t = NULL;
	for (unsigned i = 0; i < n && t == NULL; i++) {
		t = proto_types(inh[i], sel, depth + 1);
	}
	free(inh);
	return t;
}

static const char *
class_proto_types(Class c, SEL sel)
{
	for (; c != Nil; c = class_getSuperclass(c)) {
		unsigned n = 0;
		Protocol *__unsafe_unretained *ps = class_copyProtocolList(c, &n);
		const char *t = NULL;
		for (unsigned i = 0; i < n && t == NULL; i++) {
			t = proto_types(ps[i], sel, 0);
		}
		free(ps);
		if (t != NULL) {
			return t;
		}
	}
	return NULL;
}

static pthread_mutex_t missing_lock = PTHREAD_MUTEX_INITIALIZER;
static NSMutableSet *missing;

@implementation SweetMTLObject {
	__weak id<MTLDevice> _weakDevice;
	id<MTLDevice> _strongDevice;
}

- (instancetype)initWithDevice:(id<MTLDevice>)device
{
	if ((self = [super init])) {
		/* the device itself must not retain itself */
		if ((id)device == (id)self) {
			_weakDevice = device;
		} else {
			_strongDevice = device;
		}
	}
	return self;
}

- (id<MTLDevice>)device
{
	return _strongDevice ? _strongDevice : _weakDevice;
}

- (NSMethodSignature *)methodSignatureForSelector:(SEL)sel
{
	NSMethodSignature *s = [super methodSignatureForSelector:sel];
	if (s != nil) {
		return s;
	}
	const char *t = class_proto_types([self class], sel);
	s = t ? [NSMethodSignature signatureWithObjCTypes:t] : nil;
	return s ? s : [NSMethodSignature signatureWithObjCTypes:"@@:"];
}

- (void)forwardInvocation:(NSInvocation *)inv
{
	NSString *key = [NSString stringWithFormat:@"-[%s %s]", object_getClassName(self), sel_getName(inv.selector)];
	pthread_mutex_lock(&missing_lock);
	if (missing == nil) {
		missing = [NSMutableSet set];
	}
	BOOL first = ![missing containsObject:key];
	if (first) {
		[missing addObject:key];
	}
	pthread_mutex_unlock(&missing_lock);
	if (first) {
		sweetmtl_log("sweetmtl: MISSING %s %s", key.UTF8String, inv.methodSignature.methodReturnType);
	}
	NSUInteger n = inv.methodSignature.methodReturnLength;
	if (n > 0) {
		void *z = calloc(1, n);
		[inv setReturnValue:z];
		free(z);
	}
}
@end

/* ------------------------------------------------------------------------------- pixel formats */

static const struct {
	MTLPixelFormat f;
	const char *name;
	uint8_t bytes, bw, bh;
} fmts[] = {
	{MTLPixelFormatA8Unorm, "A8", 1, 1, 1},
	{MTLPixelFormatR8Unorm, "R8", 1, 1, 1},
	{MTLPixelFormatR8Unorm_sRGB, "R8_sRGB", 1, 1, 1},
	{MTLPixelFormatR8Snorm, "R8Snorm", 1, 1, 1},
	{MTLPixelFormatR8Uint, "R8Uint", 1, 1, 1},
	{MTLPixelFormatR16Unorm, "R16", 2, 1, 1},
	{MTLPixelFormatR16Float, "R16F", 2, 1, 1},
	{MTLPixelFormatR16Uint, "R16Uint", 2, 1, 1},
	{MTLPixelFormatRG8Unorm, "RG8", 2, 1, 1},
	{MTLPixelFormatRG8Unorm_sRGB, "RG8_sRGB", 2, 1, 1},
	{MTLPixelFormatB5G6R5Unorm, "B5G6R5", 2, 1, 1},
	{MTLPixelFormatA1BGR5Unorm, "A1BGR5", 2, 1, 1},
	{MTLPixelFormatABGR4Unorm, "ABGR4", 2, 1, 1},
	{MTLPixelFormatBGR5A1Unorm, "BGR5A1", 2, 1, 1},
	{MTLPixelFormatR32Uint, "R32Uint", 4, 1, 1},
	{MTLPixelFormatR32Sint, "R32Sint", 4, 1, 1},
	{MTLPixelFormatR32Float, "R32F", 4, 1, 1},
	{MTLPixelFormatRG16Unorm, "RG16", 4, 1, 1},
	{MTLPixelFormatRG16Float, "RG16F", 4, 1, 1},
	{MTLPixelFormatRGBA8Unorm, "RGBA8", 4, 1, 1},
	{MTLPixelFormatRGBA8Unorm_sRGB, "RGBA8_sRGB", 4, 1, 1},
	{MTLPixelFormatRGBA8Snorm, "RGBA8Snorm", 4, 1, 1},
	{MTLPixelFormatRGBA8Uint, "RGBA8Uint", 4, 1, 1},
	{MTLPixelFormatBGRA8Unorm, "BGRA8", 4, 1, 1},
	{MTLPixelFormatBGRA8Unorm_sRGB, "BGRA8_sRGB", 4, 1, 1},
	{MTLPixelFormatRGB10A2Unorm, "RGB10A2", 4, 1, 1},
	{MTLPixelFormatBGR10A2Unorm, "BGR10A2", 4, 1, 1},
	{MTLPixelFormatRG11B10Float, "RG11B10F", 4, 1, 1},
	{MTLPixelFormatRGB9E5Float, "RGB9E5", 4, 1, 1},
	{MTLPixelFormatBGR10_XR, "BGR10_XR", 4, 1, 1},
	{MTLPixelFormatBGR10_XR_sRGB, "BGR10_XR_sRGB", 4, 1, 1},
	{MTLPixelFormatRG32Float, "RG32F", 8, 1, 1},
	{MTLPixelFormatRGBA16Unorm, "RGBA16", 8, 1, 1},
	{MTLPixelFormatRGBA16Float, "RGBA16F", 8, 1, 1},
	{MTLPixelFormatBGRA10_XR, "BGRA10_XR", 8, 1, 1},
	{MTLPixelFormatBGRA10_XR_sRGB, "BGRA10_XR_sRGB", 8, 1, 1},
	{MTLPixelFormatRGBA32Float, "RGBA32F", 16, 1, 1},
	{MTLPixelFormatRGBA32Uint, "RGBA32Uint", 16, 1, 1},
	{MTLPixelFormatPVRTC_RGB_2BPP, "PVRTC_RGB_2BPP", 8, 8, 4},
	{MTLPixelFormatPVRTC_RGB_4BPP, "PVRTC_RGB_4BPP", 8, 4, 4},
	{MTLPixelFormatPVRTC_RGBA_2BPP, "PVRTC_RGBA_2BPP", 8, 8, 4},
	{MTLPixelFormatPVRTC_RGBA_4BPP, "PVRTC_RGBA_4BPP", 8, 4, 4},
	{MTLPixelFormatEAC_R11Unorm, "EAC_R11", 8, 4, 4},
	{MTLPixelFormatEAC_RG11Unorm, "EAC_RG11", 16, 4, 4},
	{MTLPixelFormatEAC_RGBA8, "EAC_RGBA8", 16, 4, 4},
	{MTLPixelFormatEAC_RGBA8_sRGB, "EAC_RGBA8_sRGB", 16, 4, 4},
	{MTLPixelFormatETC2_RGB8, "ETC2_RGB8", 8, 4, 4},
	{MTLPixelFormatETC2_RGB8_sRGB, "ETC2_RGB8_sRGB", 8, 4, 4},
	{MTLPixelFormatETC2_RGB8A1, "ETC2_RGB8A1", 8, 4, 4},
	{MTLPixelFormatASTC_4x4_LDR, "ASTC_4x4", 16, 4, 4},
	{MTLPixelFormatASTC_4x4_sRGB, "ASTC_4x4_sRGB", 16, 4, 4},
	{MTLPixelFormatASTC_8x8_LDR, "ASTC_8x8", 16, 8, 8},
	{MTLPixelFormatASTC_8x8_sRGB, "ASTC_8x8_sRGB", 16, 8, 8},
	{MTLPixelFormatDepth16Unorm, "D16", 2, 1, 1},
	{MTLPixelFormatDepth32Float, "D32F", 4, 1, 1},
	{MTLPixelFormatStencil8, "S8", 1, 1, 1},
	{MTLPixelFormatDepth32Float_Stencil8, "D32F_S8", 8, 1, 1},
	{MTLPixelFormatX32_Stencil8, "X32_S8", 8, 1, 1},
};

const char *
sweetmtl_format_name(MTLPixelFormat f)
{
	static char other[16][24];
	static int next;
	for (size_t i = 0; i < sizeof(fmts) / sizeof(fmts[0]); i++) {
		if (fmts[i].f == f) {
			return fmts[i].name;
		}
	}
	if (f == MTLPixelFormatInvalid) {
		return "none";
	}
	char *o = other[__atomic_fetch_add(&next, 1, __ATOMIC_RELAXED) & 15];
	snprintf(o, sizeof(other[0]), "fmt%lu", (unsigned long)f);
	return o;
}

uint32_t
sweetmtl_format_bytes(MTLPixelFormat f, uint32_t *bw, uint32_t *bh)
{
	for (size_t i = 0; i < sizeof(fmts) / sizeof(fmts[0]); i++) {
		if (fmts[i].f == f) {
			*bw = fmts[i].bw;
			*bh = fmts[i].bh;
			return fmts[i].bytes;
		}
	}
	*bw = *bh = 1;
	return 4;
}
