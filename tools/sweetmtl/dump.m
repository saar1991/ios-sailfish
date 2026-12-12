// sweetmtl-dump: what iOS 16's Metal expects from a GPU driver, read from the ObjC runtime.
// Prints, for Metal.framework, IOGPU, MetalKit and the iPhone 8 driver (AGXMetalA11.bundle, loaded
// but not used): every class with its superclass chain, protocols, ivars and methods (types, IMP
// offset in its image), and every MTL*/CAMetal* protocol with its methods. Also asks Metal for devices.
// Read-only: no GPU access, no files written (output on stdout).
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <string.h>

static void
methods(Class c, const char *kind)
{
	unsigned n = 0;
	Method *m = class_copyMethodList(c, &n);
	for (unsigned i = 0; i < n; i++) {
		IMP imp = method_getImplementation(m[i]);
		Dl_info di = {0};
		dladdr((void *)imp, &di);
		const char *img = di.dli_fname ? strrchr(di.dli_fname, '/') : NULL;
		printf("  %s%s %s @%s+%#lx\n", kind, sel_getName(method_getName(m[i])), method_getTypeEncoding(m[i]) ?: "?",
		    img ? img + 1 : "?", (unsigned long)((uintptr_t)imp - (uintptr_t)di.dli_fbase));
	}
	free(m);
}

static void
dump_class(Class c)
{
	printf("class %s", class_getName(c));
	for (Class s = class_getSuperclass(c); s; s = class_getSuperclass(s))
		printf(" : %s", class_getName(s));
	printf("  size %zu\n", class_getInstanceSize(c));
	unsigned n = 0;
	Protocol *__unsafe_unretained *p = class_copyProtocolList(c, &n);
	for (unsigned i = 0; i < n; i++)
		printf("  <%s>\n", protocol_getName(p[i]));
	free(p);
	Ivar *iv = class_copyIvarList(c, &n);
	for (unsigned i = 0; i < n; i++)
		printf("  ivar %td %s %s\n", ivar_getOffset(iv[i]), ivar_getName(iv[i]), ivar_getTypeEncoding(iv[i]) ?: "?");
	free(iv);
	objc_property_t *pr = class_copyPropertyList(c, &n);
	for (unsigned i = 0; i < n; i++)
		printf("  property %s %s\n", property_getName(pr[i]), property_getAttributes(pr[i]));
	free(pr);
	methods(object_getClass((id)c), "+");
	methods(c, "-");
}

static void
dump_image(const char *path)
{
	unsigned n = 0;
	const char **names = objc_copyClassNamesForImage(path, &n);
	printf("\n==== image %s: %u classes\n", path, n);
	for (unsigned i = 0; i < n; i++) {
		Class c = objc_getClass(names[i]);
		if (c)
			dump_class(c);
	}
	free(names);
}

static void
proto_methods(Protocol *p, BOOL req, BOOL inst)
{
	unsigned n = 0;
	struct objc_method_description *d = protocol_copyMethodDescriptionList(p, req, inst, &n);
	for (unsigned i = 0; i < n; i++)
		printf("  %s%s %s %s\n", req ? "req" : "opt", inst ? "-" : "+", sel_getName(d[i].name), d[i].types ?: "?");
	free(d);
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		setvbuf(stdout, NULL, _IOFBF, 1 << 20);
		NSBundle *agx = [NSBundle bundleWithPath:@"/System/Library/Extensions/AGXMetalA11.bundle"];
		NSError *err = nil;
		BOOL ok = [agx loadAndReturnError:&err];
		printf("AGXMetalA11 bundle load %d %s principal %s\n", ok, err ? err.description.UTF8String : "",
		    agx.principalClass ? class_getName(agx.principalClass) : "nil");
		id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
		NSArray *(*copy_all)(void) = (NSArray * (*)(void))dlsym(RTLD_DEFAULT, "MTLCopyAllDevices");
		NSArray *all = copy_all ? copy_all() : nil;
		printf("MTLCreateSystemDefaultDevice %p (%s), MTLCopyAllDevices %p count %lu\n", (__bridge void *)dev,
		    dev ? object_getClassName(dev) : "-", (void *)copy_all, (unsigned long)all.count);
		for (uint32_t i = 0; i < _dyld_image_count(); i++) {
			const char *p = _dyld_get_image_name(i);
			if (strstr(p, "/Metal.framework/Metal") || strstr(p, "/IOGPU.framework/IOGPU") ||
			    strstr(p, "/MetalKit.framework/MetalKit") || strstr(p, "AGXMetalA11") ||
			    strstr(p, "/IOAccelerator.framework/IOAccelerator") || (argc > 1 && strstr(p, argv[1])))
				dump_image(p);
		}
		// classes of QuartzCore that deal with Metal (CAMetalLayer and its drawables)
		unsigned n = 0;
		Class __unsafe_unretained *cls = objc_copyClassList(&n);
		printf("\n==== other classes with Metal in the name\n");
		for (unsigned i = 0; i < n; i++) {
			const char *nm = class_getName(cls[i]);
			const char *img = class_getImageName(cls[i]);
			if ((strstr(nm, "Metal") || strstr(nm, "MTL")) && img && !strstr(img, "/Metal.framework/") &&
			    !strstr(img, "AGXMetalA11") && !strstr(img, "/IOGPU.framework/") && !strstr(img, "/MetalKit.framework/"))
				printf("%s (%s)\n", nm, img);
			if (!strcmp(nm, "CAMetalLayer") || !strcmp(nm, "CAMetalDrawable") || !strcmp(nm, "_CAMetalLayerPrivate"))
				dump_class(cls[i]);
		}
		free(cls);
		Protocol *__unsafe_unretained *ps = objc_copyProtocolList(&n);
		printf("\n==== protocols\n");
		for (unsigned i = 0; i < n; i++) {
			const char *nm = protocol_getName(ps[i]);
			if (strncmp(nm, "MTL", 3) && strncmp(nm, "CAMetal", 7) && strncmp(nm, "_MTL", 4))
				continue;
			printf("protocol %s", nm);
			unsigned k = 0;
			Protocol *__unsafe_unretained *inh = protocol_copyProtocolList(ps[i], &k);
			for (unsigned j = 0; j < k; j++)
				printf(" <%s>", protocol_getName(inh[j]));
			free(inh);
			printf("\n");
			proto_methods(ps[i], YES, YES);
			proto_methods(ps[i], NO, YES);
			proto_methods(ps[i], YES, NO);
			proto_methods(ps[i], NO, NO);
			objc_property_t *pr = protocol_copyPropertyList(ps[i], &k);
			for (unsigned j = 0; j < k; j++)
				printf("  property %s %s\n", property_getName(pr[j]), property_getAttributes(pr[j]));
			free(pr);
		}
		free(ps);
		fflush(stdout);
	}
	return 0;
}
