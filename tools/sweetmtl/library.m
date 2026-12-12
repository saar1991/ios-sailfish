/* SweetMetal: .metallib files (function list + AIR bitcode per function), libraries and functions. */
#import "sweetmtl.h"

/*
 * .metallib: "MTLB", u16 target, u16 version major/minor, u8 type, u8 os, u16 os version major/minor,
 * then u64 file size, function list offset/size, public metadata offset/size, private metadata
 * offset/size, bitcode offset/size. Function list: u32 count, per function u32 size of its tag group
 * (size included), tags (4 chars, u16 length, data) up to "ENDT": NAME, TYPE (0 vertex, 1 fragment,
 * 2 kernel), HASH, MDSZ (u64 bitcode size), OFFT (u64 public md, private md, bitcode offsets), VERS.
 */
@interface SweetMTLFunction ()
- (instancetype)initWithLibrary:(SweetMTLLibrary *)lib name:(NSString *)name type:(MTLFunctionType)type bitcode:(NSData *)bc
			constants:(MTLFunctionConstantValues *)constants;
@end

@implementation SweetMTLLibrary {
	NSData *_data;
	NSString *_path;
	NSMutableArray<NSString *> *_names;
	NSMutableDictionary<NSString *, NSArray *> *_functions; /* name -> @[type, offset, size] */
}

static uint64_t
rd64(const uint8_t *p)
{
	uint64_t v;
	memcpy(&v, p, 8);
	return v;
}

+ (instancetype)libraryWithDevice:(id<MTLDevice>)device data:(NSData *)data path:(NSString *)path error:(NSError **)error
{
	const uint8_t *d = data.bytes;
	NSUInteger n = data.length;
	if (n < 88 || memcmp(d, "MTLB", 4) != 0) {
		if (error) {
			*error = sweetmtl_error(@"MTLLibraryErrorDomain", 2, @"%@: not a metallib (%lu bytes)", path, (unsigned long)n);
		}
		return nil;
	}
	uint64_t flo = rd64(d + 24), bco = rd64(d + 72), bcs = rd64(d + 80);
	if (flo + 4 > n || bco + bcs > n) {
		if (error) {
			*error = sweetmtl_error(@"MTLLibraryErrorDomain", 2, @"%@: bad metallib header", path);
		}
		return nil;
	}
	SweetMTLLibrary *lib = [[SweetMTLLibrary alloc] initWithDevice:device];
	lib->_data = data;
	lib->_path = path;
	lib->_names = [NSMutableArray array];
	lib->_functions = [NSMutableDictionary dictionary];
	uint32_t count;
	memcpy(&count, d + flo, 4);
	uint64_t o = flo + 4;
	unsigned counts[4] = {0};
	for (uint32_t i = 0; i < count && o + 4 <= n; i++) {
		uint32_t gsz;
		memcpy(&gsz, d + o, 4);
		uint64_t p = o + 4, end = o + gsz;
		NSString *name = nil;
		uint8_t type = 0xff;
		uint64_t mdsz = 0, bcoff = 0;
		while (p + 4 <= end && p + 4 <= n) {
			const uint8_t *tag = d + p;
			p += 4;
			if (memcmp(tag, "ENDT", 4) == 0) {
				break;
			}
			uint16_t sz;
			memcpy(&sz, d + p, 2);
			p += 2;
			if (p + sz > n) {
				break;
			}
			if (memcmp(tag, "NAME", 4) == 0) {
				name = [[NSString alloc] initWithBytes:d + p length:strnlen((const char *)d + p, sz) encoding:NSUTF8StringEncoding];
			} else if (memcmp(tag, "TYPE", 4) == 0 && sz >= 1) {
				type = d[p];
			} else if (memcmp(tag, "MDSZ", 4) == 0 && sz >= 8) {
				mdsz = rd64(d + p);
			} else if (memcmp(tag, "OFFT", 4) == 0 && sz >= 24) {
				bcoff = rd64(d + p + 16);
			}
			p += sz;
		}
		o = end;
		if (name == nil) {
			continue;
		}
		MTLFunctionType ft = type == 0 ? MTLFunctionTypeVertex : type == 1 ? MTLFunctionTypeFragment
				   : type == 2 ? MTLFunctionTypeKernel : MTLFunctionTypeVisible;
		counts[type < 3 ? type : 3]++;
		[lib->_names addObject:name];
		lib->_functions[name] = @[ @(ft), @(bco + bcoff), @(mdsz) ];
	}
	sweetmtl_log("sweetmtl: library %s: %lu functions (%u vertex, %u fragment, %u kernel, %u other)", path.UTF8String,
		     (unsigned long)lib->_names.count, counts[0], counts[1], counts[2], counts[3]);
	return lib;
}

- (NSArray<NSString *> *)functionNames
{
	SWEET_TRACE();
	return [_names copy];
}
- (MTLLibraryType)type
{
	return MTLLibraryTypeExecutable;
}
- (NSString *)installName
{
	return nil;
}
- (id<MTLFunction>)functionNamed:(NSString *)name constants:(MTLFunctionConstantValues *)constants
{
	NSArray *f = _functions[name];
	if (f == nil) {
		SWEET_LOGN(40, "sweetmtl: library %s has no function %s", _path.lastPathComponent.UTF8String, name.UTF8String);
		return nil;
	}
	NSUInteger off = [f[1] unsignedIntegerValue], size = [f[2] unsignedIntegerValue];
	NSData *bc = off + size <= _data.length ? [_data subdataWithRange:NSMakeRange(off, size)] : nil;
	return [[SweetMTLFunction alloc] initWithLibrary:self name:name type:[f[0] unsignedIntegerValue] bitcode:bc constants:constants];
}
- (id<MTLFunction>)newFunctionWithName:(NSString *)name
{
	SWEET_TRACE();
	return [self functionNamed:name constants:nil];
}
- (id<MTLFunction>)newFunctionWithName:(NSString *)name
			 constantValues:(MTLFunctionConstantValues *)constants
				  error:(NSError **)error
{
	SWEET_TRACE();
	id<MTLFunction> f = [self functionNamed:name constants:constants];
	if (f == nil && error) {
		*error = sweetmtl_error(@"MTLLibraryErrorDomain", 5, @"function %@ not found", name);
	}
	return f;
}
/* SPI VectorKit uses (pipeline libraries are precompiled AGX code; we compile ourselves) */
- (id<MTLFunction>)newFunctionWithName:(NSString *)name
			 constantValues:(MTLFunctionConstantValues *)constants
			pipelineLibrary:(id)pipelineLibrary
				  error:(NSError **)error
{
	SWEET_TRACE();
	return [self newFunctionWithName:name constantValues:constants error:error];
}
- (void)newFunctionWithName:(NSString *)name
	     constantValues:(MTLFunctionConstantValues *)constants
	  completionHandler:(void (^)(id<MTLFunction>, NSError *))handler
{
	SWEET_TRACE();
	NSError *e = nil;
	id<MTLFunction> f = [self newFunctionWithName:name constantValues:constants error:&e];
	handler(f, e);
}
- (id<MTLFunction>)newFunctionWithDescriptor:(MTLFunctionDescriptor *)d error:(NSError **)error
{
	SWEET_TRACE();
	return [self newFunctionWithName:d.name constantValues:d.constantValues error:error];
}
- (void)newFunctionWithDescriptor:(MTLFunctionDescriptor *)d completionHandler:(void (^)(id<MTLFunction>, NSError *))handler
{
	SWEET_TRACE();
	NSError *e = nil;
	id<MTLFunction> f = [self newFunctionWithDescriptor:d error:&e];
	handler(f, e);
}
@end

/* Metal's own objects for a function constant and the lookup of its value (iOS 16 Metal, runtime dump) */
@interface NSObject (SweetMTLFunctionConstants)
- (id)initWithName:(NSString *)name type:(MTLDataType)type index:(NSUInteger)index required:(BOOL)required;
- (const void *)constantValueWithFunctionConstant:(id)constant;
@end

static MTLDataType
data_type(const char *t, unsigned *bytes)
{
	static const struct {
		const char *name;
		MTLDataType type;
		unsigned bytes;
	} base[] = {
		{"bool", MTLDataTypeBool, 1},   {"char", MTLDataTypeChar, 1},	 {"uchar", MTLDataTypeUChar, 1},
		{"short", MTLDataTypeShort, 2}, {"ushort", MTLDataTypeUShort, 2}, {"half", MTLDataTypeHalf, 2},
		{"int", MTLDataTypeInt, 4},	{"uint", MTLDataTypeUInt, 4},	 {"float", MTLDataTypeFloat, 4},
	};
	size_t n = strcspn(t, "234");
	unsigned vec = t[n] ? (unsigned)(t[n] - '0') : 1;
	for (size_t i = 0; i < sizeof(base) / sizeof(base[0]); i++) {
		if (strlen(base[i].name) == n && strncmp(base[i].name, t, n) == 0) {
			*bytes = base[i].bytes * vec;
			/* vector types follow their scalar type: float2 = Float + 1, ... */
			return (MTLDataType)(base[i].type + (vec - 1));
		}
	}
	*bytes = 4;
	return MTLDataTypeNone;
}

/* sweetmtl_fc_lookup: the value the app gave for a function constant (by name or index) */
static bool
fc_lookup(void *user, const char *name, unsigned index, const char *type, void *value, unsigned size)
{
	SweetMTLFunction *f = (__bridge SweetMTLFunction *)user;
	MTLFunctionConstantValues *cv = f.constantValues;
	static Class ci;
	if (ci == Nil) {
		ci = NSClassFromString(@"MTLFunctionConstantInternal");
	}
	if (cv == nil || ci == Nil || ![cv respondsToSelector:@selector(constantValueWithFunctionConstant:)]) {
		return false;
	}
	unsigned bytes = 4;
	MTLDataType dt = data_type(type, &bytes);
	id c = [[ci alloc] initWithName:@(name) type:dt index:index required:NO];
	const void *p = [cv constantValueWithFunctionConstant:c];
	if (p != NULL) {
		memcpy(value, p, MIN(bytes, size));
	}
	SWEET_LOGN(60, "sweetmtl: function constant %s (%s, index %u) of %s: %s%s", name, type, index, f.name.UTF8String,
		   p ? "set" : "not set", p && dt == MTLDataTypeBool ? (*(const uint8_t *)p ? " (true)" : " (false)") : "");
	return p != NULL;
}

@implementation SweetMTLFunction {
	SweetMTLLibrary *_library;
	char *_cname;
}
- (instancetype)initWithLibrary:(SweetMTLLibrary *)lib name:(NSString *)name type:(MTLFunctionType)type bitcode:(NSData *)bc
			constants:(MTLFunctionConstantValues *)constants
{
	if ((self = [super initWithDevice:lib.device])) {
		_library = lib;
		_name = [name copy];
		_functionType = type;
		_bitcode = bc;
		_constantValues = [constants copy];
	}
	return self;
}
- (void)dealloc
{
	free(_cname);
}
- (struct smtl_function)smtlFunction
{
	@synchronized(self) {
		if (_cname == NULL) {
			_cname = strdup(_name.UTF8String);
		}
	}
	return (struct smtl_function){
		.bitcode = _bitcode.bytes,
		.size = _bitcode.length,
		.name = _cname,
		.fc = fc_lookup,
		.fc_user = (__bridge void *)self,
	};
}
- (MTLPatchType)patchType
{
	return MTLPatchTypeNone;
}
- (NSInteger)patchControlPointCount
{
	return -1;
}
- (MTLFunctionOptions)options
{
	return MTLFunctionOptionNone;
}
- (NSArray<MTLVertexAttribute *> *)vertexAttributes
{
	SWEET_TRACE();
	return @[];
}
- (NSArray<MTLAttribute *> *)stageInputAttributes
{
	SWEET_TRACE();
	return @[];
}
- (NSDictionary<NSString *, MTLFunctionConstant *> *)functionConstantsDictionary
{
	SWEET_TRACE();
	return @{};
}
@end
