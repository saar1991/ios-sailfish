/*
 * mg.m: MobileGestalt answers and overrides.
 *   sweetgps mg KEY...            MGCopyAnswer for each key, its obfuscated cache name and the cache override, if any
 *   sweetgps mgset KEY VALUE      put an override into the MobileGestalt cache (CacheExtra), backup first;
 *                                 VALUE true/false/integer/string, "-" removes the override
 *   sweetgps ioroot [PROP...]     properties of IODeviceTree:/ as user space sees them
 * Why (2026-12-10): locationd's CLPlatformInfo::queryEmbeddedSystemHardware() looks up MobileGestalt "HWModelStr";
 * on this port it has no answer, so the hardware type is unknown, CLPlatformInfo::getProviders() returns 0 and no
 * location provider exists, not even CLSimulatedLocationProvider (+isSupported needs provider bit 0x2000).
 * The cache override is what tools such as Nugget use: CacheExtra[base64(md5("MGCopyAnswer" + key))] = value.
 * Processes read the cache when they start, so restart a daemon after mgset.
 */
#import <Foundation/Foundation.h>
#import <CommonCrypto/CommonDigest.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <mach-o/dyld.h>

#include "sweetgps.h"

#define MG_CACHE "/private/var/containers/Shared/SystemGroup/systemgroup.com.apple.mobilegestaltcache/Library/Caches/com.apple.MobileGestalt.plist"

static NSString *
mg_obf(const char *key)
{
	NSString *s = [@"MGCopyAnswer" stringByAppendingString:@(key)];
	NSData *d = [s dataUsingEncoding:NSUTF8StringEncoding];
	unsigned char md[CC_MD5_DIGEST_LENGTH];
	CC_MD5(d.bytes, (CC_LONG)d.length, md);
	NSString *b = [[NSData dataWithBytes:md length:sizeof md] base64EncodedStringWithOptions:0];
	return [b stringByTrimmingCharactersInSet:[NSCharacterSet characterSetWithCharactersInString:@"="]];
}

static NSString *
mg_desc(id v)
{
	if (v == nil) {
		return @"(no answer)";
	}
	if ([v isKindOfClass:[NSString class]]) {
		return [NSString stringWithFormat:@"\"%@\"", v];
	}
	if ([v isKindOfClass:[NSData class]]) {
		return [NSString stringWithFormat:@"<%lu bytes>", (unsigned long)[v length]];
	}
	return [[v description] stringByReplacingOccurrencesOfString:@"\n" withString:@" "];
}

int
mg_cmd(int argc, char **argv)
{
	@autoreleasepool {
		void *h = dlopen("/usr/lib/libMobileGestalt.dylib", RTLD_LAZY);
		CFTypeRef (*mg)(CFStringRef, CFDictionaryRef) = h ? (CFTypeRef(*)(CFStringRef, CFDictionaryRef))dlsym(h, "MGCopyAnswer") : NULL;
		NSDictionary *cache = [NSDictionary dictionaryWithContentsOfFile:@MG_CACHE];
		NSDictionary *extra = cache[@"CacheExtra"];
		printf("cache: %s, %lu overrides/extras\n", cache ? "read" : "NOT READ", (unsigned long)extra.count);
		for (int i = 0; i < argc; i++) {
			id v = nil;
			if (mg) {
				CFStringRef k = CFStringCreateWithCString(NULL, argv[i], kCFStringEncodingUTF8);
				v = CFBridgingRelease(mg(k, NULL));
				CFRelease(k);
			}
			NSString *o = mg_obf(argv[i]);
			printf("%s = %s   [cache key %s: %s]\n", argv[i], mg_desc(v).UTF8String, o.UTF8String,
			    extra[o] ? mg_desc(extra[o]).UTF8String : "not in CacheExtra");
		}
	}
	return 0;
}

int
mgset_cmd(int argc, char **argv)
{
	@autoreleasepool {
		if (argc < 2) {
			printf("usage: sweetgps mgset KEY VALUE (true/false/number/string, - = remove)\n");
			return 2;
		}
		NSString *path = @MG_CACHE;
		NSData *raw = [NSData dataWithContentsOfFile:path];
		if (raw == nil) {
			printf("mgset: cannot read %s\n", MG_CACHE);
			return 1;
		}
		NSString *bk = @"/var/mobile/gps/MobileGestalt-original.plist";
		if (![[NSFileManager defaultManager] fileExistsAtPath:bk]) {
			[raw writeToFile:bk atomically:YES];
			printf("mgset: original saved as %s\n", bk.UTF8String);
		}
		NSPropertyListFormat fmt = NSPropertyListBinaryFormat_v1_0;
		NSError *err = nil;
		NSMutableDictionary *c = [NSPropertyListSerialization propertyListWithData:raw options:NSPropertyListMutableContainersAndLeaves
		                                                                  format:&fmt error:&err];
		if (c == nil) {
			printf("mgset: cannot parse the cache: %s\n", err.description.UTF8String);
			return 1;
		}
		NSMutableDictionary *extra = c[@"CacheExtra"];
		if (extra == nil) {
			extra = [NSMutableDictionary dictionary];
			c[@"CacheExtra"] = extra;
		}
		NSString *o = mg_obf(argv[0]);
		const char *s = argv[1];
		char *end = NULL;
		long long n = strtoll(s, &end, 0);
		id nv = !strcmp(s, "true") ? @YES : !strcmp(s, "false") ? @NO : !strcmp(s, "-") ? nil :
		        (*s && end && *end == '\0') ? @(n) : @(s);
		printf("mgset: %s (%s): %s -> %s\n", argv[0], o.UTF8String, mg_desc(extra[o]).UTF8String, nv ? mg_desc(nv).UTF8String : "(removed)");
		if (nv) {
			extra[o] = nv;
		} else {
			[extra removeObjectForKey:o];
		}
		NSData *out = [NSPropertyListSerialization dataWithPropertyList:c format:fmt options:0 error:&err];
		if (out == nil || ![out writeToFile:path atomically:YES]) {
			printf("mgset: cannot write the cache: %s\n", err ? err.description.UTF8String : "write failed");
			return 1;
		}
		printf("mgset: saved (%lu bytes); restart the daemons that should see it\n", (unsigned long)out.length);
	}
	return 0;
}

/* IOKit has no public headers in the iOS SDK */
typedef unsigned int io_object_t_;
extern const unsigned int kIOMasterPortDefault;
io_object_t_ IORegistryEntryFromPath(unsigned int mainPort, const char *path);
CFTypeRef IORegistryEntryCreateCFProperty(io_object_t_ entry, CFStringRef key, CFAllocatorRef allocator, unsigned int options);
int IOObjectRelease(io_object_t_ o);

int
ioroot_cmd(int argc, char **argv)
{
	@autoreleasepool {
		static const char *def[] = { "compatible", "model", "target-type", "target-sub-type", "product-name", "device-tree-tag", NULL };
		io_object_t_ r = IORegistryEntryFromPath(kIOMasterPortDefault, "IODeviceTree:/");
		if (r == 0) {
			printf("ioroot: no IODeviceTree:/\n");
			return 1;
		}
		int n = 0;
		while (def[n]) n++;
		const char **keys = argc > 0 ? (const char **)argv : def;
		int count = argc > 0 ? argc : n;
		for (int i = 0; i < count; i++) {
			CFStringRef k = CFStringCreateWithCString(NULL, keys[i], kCFStringEncodingUTF8);
			id v = CFBridgingRelease(IORegistryEntryCreateCFProperty(r, k, NULL, 0));
			CFRelease(k);
			if ([v isKindOfClass:[NSData class]]) {
				NSData *dd = v;
				NSMutableString *s = [NSMutableString string];
				const char *b = dd.bytes;
				for (NSUInteger j = 0; j < dd.length; j++) {
					[s appendFormat:@"%c", b[j] ? (b[j] >= 32 && b[j] < 127 ? b[j] : '.') : '|'];
				}
				printf("%s = '%s' (%lu bytes)\n", keys[i], s.UTF8String, (unsigned long)dd.length);
			} else {
				printf("%s = %s\n", keys[i], mg_desc(v).UTF8String);
			}
		}
		IOObjectRelease(r);
	}
	return 0;
}

/*
 * "sweetgps mgsym": where MobileGestalt's device-type functions are, unslid (shared-cache addresses), so they can be
 * read in the cache dump. locationd's CLPlatformInfo::queryEmbeddedSystemHardware() asks MGIsDeviceOfType(...) for
 * each known model and on this port gets "unknown HW model" although HWModelStr is "D20AP" (2026-12-10 08:42).
 */
int
mgsym_cmd(int argc, char **argv)
{
	static const char *syms[] = { "MGIsDeviceOfType", "MGIsDeviceOneOfType", "MGCopyAnswer", "MGGetBoolAnswer", "MGGetSInt32Answer",
		"MGCopyAnswerWithError", NULL };
	void *h = dlopen("/usr/lib/libMobileGestalt.dylib", RTLD_LAZY);
	intptr_t slide = 0;
	for (uint32_t i = 0; i < _dyld_image_count(); i++) {
		const char *n = _dyld_get_image_name(i);
		if (n && strstr(n, "libMobileGestalt.dylib")) {
			slide = _dyld_get_image_vmaddr_slide(i);
			printf("libMobileGestalt: header %p, slide %#lx\n", (void *)_dyld_get_image_header(i), (long)slide);
		}
	}
	for (int i = 0; syms[i]; i++) {
		void *p = h ? dlsym(h, syms[i]) : NULL;
		printf("%-24s %p  unslid %#lx\n", syms[i], p, p ? (unsigned long)((uintptr_t)p - slide) : 0UL);
	}
	return 0;
}
