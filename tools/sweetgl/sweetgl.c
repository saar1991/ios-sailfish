/*
 * sweetgl: Mesa (gallium freedreno + GLES) as a library for iOS processes.
 *
 * A minimal gallium frontend after Mesa's Haiku one (frontends/hgl): one
 * pipe_screen over the msm emulation in sweet_drm.c, GLES contexts made
 * current without a drawable (surfaceless: CoreAnimation draws into FBOs
 * only). IOSurfaces will come in as EGL-style images (get_egl_image).
 *
 * SWEETGL_TEST=1 in the environment runs sweetgl_selftest() on a thread at
 * load: an offscreen triangle, read back and checked, result in the kernel
 * log as "sweetgl: ...".
 */
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <mach/mach_time.h>

#include "pipe/p_screen.h"
#include "pipe/p_context.h"
#include "frontend/api.h"
#include "state_tracker/st_context.h"
#include "util/driconf.h"
#include "util/xmlconfig.h"
#ifdef SWEETGL_SOFTPIPE
#include "softpipe/sp_public.h"
#ifdef SWEETGL_LLVMPIPE
#include "llvmpipe/lp_public.h"
#endif
#ifdef SWEETGL_PANFROST
#include "panfrost/drm/panfrost_drm_public.h"
#include "renderonly/renderonly.h"
#endif
#else
#include "freedreno/drm/freedreno_drm_public.h"
#include "renderonly/renderonly.h"
#endif
#include <GLES3/gl3.h>

#include "sweet_drm.h"
#include "sweetgl.h"

static const driOptionDescription sweetgl_driconf[] = {
#include "pipe-loader/driinfo_gallium.h"
#ifndef SWEETGL_SOFTPIPE
#include "freedreno/driinfo_freedreno.h"
#endif
#ifdef SWEETGL_PANFROST
#include "panfrost/driinfo_panfrost.h"
#endif
};

/* 1: the screen is panfrost on the Mali-G610 (eagl.c: GPU paths, no CPU fast paths) */
int sweetgl_gpu;
static driOptionCache opt_info, opts;

#ifdef SWEETGL_PANFROST
/* panfrost links these from renderonly.c (which needs libdrm); without a KMS device they are never called */
void
renderonly_scanout_destroy(struct renderonly_scanout *scanout, struct renderonly *ro)
{
	(void)scanout;
	(void)ro;
}

struct renderonly_scanout *
renderonly_create_gpu_import_for_resource(struct pipe_resource *rsc, struct renderonly *ro,
    struct winsys_handle *out_handle)
{
	(void)rsc;
	(void)ro;
	(void)out_handle;
	return NULL;
}

struct renderonly_scanout *
renderonly_create_kms_dumb_buffer_for_resource(struct pipe_resource *rsc, struct renderonly *ro,
    struct winsys_handle *out_handle)
{
	(void)rsc;
	(void)ro;
	(void)out_handle;
	return NULL;
}

int sweet_panthor_open(void);

/*
 * The GPU (panfrost, xnu 0327+ with the firmware in /var/mobile/gpu) when SGLDRIVER=panfrost, or when no
 * SGLDRIVER is set and /private/var/mobile/gpu/sweetgl-driver starts with "panfrost". Delete the file (or put
 * anything else in it) and restart backboardd for llvmpipe again.
 */
#define SWEETGL_DRIVER_FILE "/private/var/mobile/gpu/sweetgl-driver"
static bool
sweetgl_want_gpu(const char *drv)
{
	if (drv != NULL) {
		return strcmp(drv, "panfrost") == 0;
	}
	char buf[16] = "";
	int fd = open(SWEETGL_DRIVER_FILE, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return false;
	}
	ssize_t n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	return n >= 8 && strncmp(buf, "panfrost", 8) == 0;
}

/*
 * A guard against a GPU path that takes backboardd down or stops its frames: each GPU start counts in
 * SWEETGL_TRIES_FILE, and 120 frames (EAGL flushes) at least 20 s after the start clear it
 * (sweetgl_gpu_frame); after 3 starts that did not get there the GPU is skipped (llvmpipe) until the file is
 * deleted.
 */
#define SWEETGL_TRIES_FILE "/private/var/mobile/gpu/sweetgl-gpu-tries"
static uint64_t gpu_start;

void sweetgl_gpu_frame(void);
void
sweetgl_gpu_frame(void)
{
	static unsigned frames;
	static int cleared;
	if (cleared || ++frames < 120) {
		return;
	}
	static mach_timebase_info_data_t tb;
	if (tb.denom == 0) {
		mach_timebase_info(&tb);
	}
	if ((mach_absolute_time() - gpu_start) * tb.numer / tb.denom < 20000000000ull) {
		return;
	}
	cleared = 1;
	int fd = open(SWEETGL_TRIES_FILE, O_WRONLY | O_TRUNC | O_CLOEXEC);
	if (fd >= 0) {
		(void)write(fd, "0\n", 2);
		close(fd);
	}
	sweet_drm_log("sweetgl: panfrost: %u frames, running fine: failed-start count cleared", frames);
}

/*
 * After a GPU failure (sweetgl_gpu_failed) the tries file says 3, and this file (in a directory backboardd can
 * write even when the tries file is not its own) exists: either keeps the GPU off.
 */
#define SWEETGL_GPU_OFF_FILE "/private/var/tmp/sweetgl/gpu-off"

void
sweetgl_gpu_failed(const char *why)
{
	bool test = strncmp(getprogname(), "sweetgl-", 8) == 0;
	if (!test) {
		int fd = open(SWEETGL_TRIES_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
		int ok = fd >= 0 && write(fd, "3\n", 2) == 2;
		if (fd >= 0) {
			close(fd);
		}
		mkdir("/private/var/tmp/sweetgl", 0755);
		fd = open(SWEETGL_GPU_OFF_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
		if (fd >= 0) {
			(void)write(fd, why, strlen(why));
			(void)write(fd, "\n", 1);
			close(fd);
		}
		sweet_drm_log("sweetgl: GPU failure (%s): llvmpipe from the next start (%s %s; %s)", why,
		    SWEETGL_TRIES_FILE, ok ? "set to 3" : "NOT WRITABLE", fd >= 0 ? SWEETGL_GPU_OFF_FILE " written" :
		    "the off file not writable either");
	} else {
		sweet_drm_log("sweetgl: GPU failure (%s)", why);
	}
	const char *c = getenv("SWEETGL_GPU_FAILURE");
	if (c != NULL && strcmp(c, "continue") == 0) {
		return;
	}
	sweet_drm_log("sweetgl: GPU failure: abort (%s restarts on the CPU)", getprogname());
	abort();
}

static bool
sweetgl_tries_ok(void)
{
	if (strncmp(getprogname(), "sweetgl-", 8) == 0) {
		return true;    /* test programs */
	}
	if (access(SWEETGL_GPU_OFF_FILE, F_OK) == 0) {
		sweet_drm_log("sweetgl: panfrost skipped: an earlier GPU failure (see %s; delete it and reset %s to retry)",
		    SWEETGL_GPU_OFF_FILE, SWEETGL_TRIES_FILE);
		return false;
	}
	char buf[16] = "";
	int tries = 0;
	int fd = open(SWEETGL_TRIES_FILE, O_RDONLY | O_CLOEXEC);
	if (fd >= 0) {
		ssize_t n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		tries = n > 0 ? atoi(buf) : 0;
	}
	if (tries >= 3) {
		sweet_drm_log("sweetgl: panfrost skipped: %d starts in a row did not reach 120 frames (delete %s to retry)",
		    tries, SWEETGL_TRIES_FILE);
		return false;
	}
	fd = open(SWEETGL_TRIES_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd >= 0) {
		snprintf(buf, sizeof(buf), "%d\n", tries + 1);
		(void)write(fd, buf, strlen(buf));
		close(fd);
	}
	gpu_start = mach_absolute_time();
	sweet_drm_log("sweetgl: panfrost start %d of 3 (cleared after 120 frames and 20 s)", tries + 1);
	return true;
}

static struct pipe_screen *
sweetgl_panfrost_screen(void)
{
	if (!sweetgl_tries_ok()) {
		return NULL;
	}
	int fd = sweet_panthor_open();
	if (fd < 0) {
		sweet_drm_log("sweetgl: panfrost: no SweetMali service (kernel 0327+, firmware?)");
		return NULL;
	}
	/*
	 * nofp16: CA's shaders count on Apple's mediump/lowp being enough for texture coordinates and corner
	 * shapes; fp16 is not (seen with freedreno: App Library pod corners, the wallpaper "+").
	 */
	setenv("PAN_MESA_DEBUG", "nofp16", 0);
	struct pipe_screen_config cfg = {.options = &opts, .options_info = &opt_info};
	struct pipe_screen *screen = panfrost_drm_screen_create(fd, &cfg);
	if (screen == NULL) {
		sweet_drm_log("sweetgl: panfrost screen creation failed");
		close(fd);
	}
	return screen;
}
#endif

#ifndef SWEETGL_SOFTPIPE
/* freedreno calls these only with a renderonly device (KMS scanout); we pass none */
void
renderonly_scanout_destroy(struct renderonly_scanout *scanout, struct renderonly *ro)
{
	(void)scanout;
	(void)ro;
}

struct renderonly_scanout *
renderonly_create_gpu_import_for_resource(struct pipe_resource *rsc, struct renderonly *ro,
    struct winsys_handle *out_handle)
{
	(void)rsc;
	(void)ro;
	(void)out_handle;
	return NULL;
}
#endif /* !SWEETGL_SOFTPIPE */

struct sweetgl_ctx {
	struct st_context *st;
	int api;
};

static int
sweetgl_get_param(struct pipe_frontend_screen *fscreen, enum st_manager_param param)
{
	(void)fscreen;
	(void)param;
	return 0;
}

static pthread_mutex_t init_lock = PTHREAD_MUTEX_INITIALIZER;
static struct pipe_frontend_screen *fscreen;

void
sweet_drm_log(const char *fmt, ...)
{
	static int fd = -1;
	if (fd < 0) {
		fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
	}
	char line[512];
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
	static int to_stderr = -1;
	if (to_stderr < 0) {
		const char *e = getenv("SWEETGL_STDERR");
		to_stderr = e != NULL && e[0] == '1';
	}
	if (to_stderr) {
		(void)write(2, line, n);
	}
}

#ifdef SWEETGL_LLVMPIPE
#ifndef SWEETGL_BUILD_ID
#define SWEETGL_BUILD_ID "local"
#endif
/*
 * Mesa's on-disk shader cache (built with -Dshader-cache=enabled): llvmpipe
 * keeps the AArch64 code of every shader variant it compiled, Mesa the
 * compiled GLSL, so the 1-6 s first-use stalls happen once, not every boot.
 * Mesa keys llvmpipe's cache on the dylib file's mtime, which a raw install
 * into the ramdisk's blocks does not change: each build gets its own
 * directory (SWEETGL_BUILD_ID, the CI run). MESA_SHADER_CACHE_DIR in the
 * environment wins; SGLCACHE=0 turns the cache off.
 */
static void
sweetgl_cache_setup(void)
{
	const char *off = getenv("SGLCACHE");
	if (off != NULL && strcmp(off, "0") == 0) {
		setenv("MESA_SHADER_CACHE_DISABLE", "true", 1);
		sweet_drm_log("sweetgl: shader cache off (SGLCACHE=0)");
		return;
	}
	const char *dir = getenv("MESA_SHADER_CACHE_DIR");
	if (dir != NULL) {
		sweet_drm_log("sweetgl: shader cache in %s (environment)", dir);
		return;
	}
	static const char *roots[] = {
		"/private/var/mobile/Library/Caches/sweetgl",
		"/private/var/tmp/sweetgl",
	};
	for (size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); i++) {
		char path[256];
		if (mkdir(roots[i], 0755) != 0 && errno != EEXIST) {
			sweet_drm_log("sweetgl: shader cache: mkdir %s: %s", roots[i], strerror(errno));
			continue;
		}
		snprintf(path, sizeof(path), "%s/%s", roots[i], SWEETGL_BUILD_ID);
		if (mkdir(path, 0755) != 0 && errno != EEXIST) {
			sweet_drm_log("sweetgl: shader cache: mkdir %s: %s", path, strerror(errno));
			continue;
		}
		if (access(path, W_OK) != 0) {
			sweet_drm_log("sweetgl: shader cache: %s not writable: %s", path, strerror(errno));
			continue;
		}
		setenv("MESA_SHADER_CACHE_DIR", path, 1);
		sweet_drm_log("sweetgl: shader cache in %s (uid %d)", path, (int)getuid());
		return;
	}
	sweet_drm_log("sweetgl: shader cache: no writable directory, off");
	setenv("MESA_SHADER_CACHE_DISABLE", "true", 1);
}
#endif

bool
sweetgl_init(void)
{
	pthread_mutex_lock(&init_lock);
	if (fscreen == NULL) {
#ifdef SWEETGL_SOFTPIPE
		/*
		 * wp210 (MT6895, Mali-G610, no GPU driver): Mesa softpipe on the CPU.
		 * IOSurfaces become softpipe display targets over their own memory
		 * (sweet_sw.c), so CoreAnimation renders straight into them.
		 */
		driParseOptionInfo(&opt_info, sweetgl_driconf, ARRAY_SIZE(sweetgl_driconf));
		struct pipe_screen *sscreen = NULL;
#ifdef SWEETGL_LLVMPIPE
		/*
		 * The llvmpipe build (build-llvmpipe.sh) also carries softpipe:
		 * SGLDRIVER=softpipe picks it, anything else llvmpipe, which turns
		 * shaders into AArch64 code with LLVM (the kernel must let the
		 * process run unsigned pages: boot-arg sweetjit) and spreads the
		 * rasterization over LP_NUM_THREADS threads (default: every CPU).
		 */
		const char *drv = getenv("SGLDRIVER");
		sweetgl_cache_setup();
#ifdef SWEETGL_PANFROST
		if (sweetgl_want_gpu(drv)) {
			sscreen = sweetgl_panfrost_screen();
			sweetgl_gpu = sscreen != NULL;
			if (sscreen == NULL) {
				sweet_drm_log("sweetgl: panfrost failed, llvmpipe instead");
			}
		}
		if (sscreen == NULL && (drv == NULL || strcmp(drv, "softpipe") != 0)) {
#else
		if (drv == NULL || strcmp(drv, "softpipe") != 0) {
#endif
			sscreen = llvmpipe_create_screen(sweet_sw_winsys_create());
			if (sscreen == NULL) {
				sweet_drm_log("sweetgl: llvmpipe screen creation failed, trying softpipe");
			}
		}
#endif
		if (sscreen == NULL) {
			sscreen = softpipe_create_screen(sweet_sw_winsys_create());
		}
		if (sscreen == NULL) {
			sweet_drm_log("sweetgl: softpipe screen creation failed");
		} else {
			fscreen = calloc(1, sizeof(*fscreen));
			fscreen->screen = sscreen;
			fscreen->get_param = sweetgl_get_param;  /* called unconditionally by st_api_create_context */
			sweetgl_image_hooks(fscreen);
			sweet_drm_log("sweetgl: screen %s (%s)", sscreen->get_name(sscreen),
			    sscreen->get_vendor(sscreen));
#ifdef SWEETGL_LLVMPIPE
			{
				/* why Mesa could not name the dylib's mtime (the cache id): log 2fbde5ff */
				extern int sweetgl_lp_cache_id_fallback;
				Dl_info di;
				struct stat st;
				int ok = dladdr((void *)sweetgl_init, &di) != 0 && di.dli_fname != NULL;
				int sr = ok ? stat(di.dli_fname, &st) : -1;
				int se = sr == 0 ? 0 : errno;
				sweet_drm_log("sweetgl: build %s, disk shader cache %s, id %s; dladdr %s, stat %d errno %d mtime %ld; "
				    "uid %d/%d gid %d/%d", SWEETGL_BUILD_ID,
				    sscreen->get_disk_shader_cache != NULL && sscreen->get_disk_shader_cache(sscreen) != NULL ?
				    "on" : "off", sweetgl_lp_cache_id_fallback ? "from the build id" : "from the dylib's mtime",
				    ok ? di.dli_fname : "failed", sr, se, sr == 0 ? (long)st.st_mtime : 0L,
				    (int)getuid(), (int)geteuid(), (int)getgid(), (int)getegid());
				/* for the kernel's sweetprof PC samples: where this dylib and the shared cache are (the
				 * cache's unslid start is 0x180000000; notes/tools/prof-images.py) */
				/* private (dyld_priv.h), maybe not in the SDK's stubs: looked up at run time */
				const void *(*scr)(size_t *) = (const void *(*)(size_t *))dlsym(RTLD_DEFAULT,
				    "_dyld_get_shared_cache_range");
				size_t sclen = 0;
				const void *sc = scr != NULL ? scr(&sclen) : NULL;
				sweet_drm_log("sweetgl: images: sweetgl.dylib at %p; shared cache at %p (%#zx bytes, slide %#llx)",
				    ok ? di.dli_fbase : NULL, sc, sclen,
				    sc != NULL ? (unsigned long long)((uintptr_t)sc - 0x180000000ull) : 0ull);
			}
#endif
		}
#else
		int fd = sweet_drm_open();
		if (fd >= 0) {
			/*
			 * Render straight to memory, no GMEM tiles: tile restore/resolve
			 * covers whole 32-row blocks past the end of IOSurfaces that were
			 * not padded for it (GPU fault on the display surface, boot 0154a).
			 */
			setenv("FD_MESA_DEBUG", "sysmem,nofp16", 0);
			/*
			 * nofp16: CA's shaders count on Apple's mediump/lowp being enough for
			 * texture coordinates and corner shapes; fp16 is not (App
			 * Library pod corners/backdrops, the wallpaper "+").
			 */
			setenv("IR3_SHADER_DEBUG", "nofp16", 0);
			/* fd_screen_create fills opts from opt_info (no xmlconfig: defaults) */
			driParseOptionInfo(&opt_info, sweetgl_driconf, ARRAY_SIZE(sweetgl_driconf));
			struct pipe_screen_config cfg = {.options = &opts, .options_info = &opt_info};
			struct pipe_screen *screen = fd_drm_screen_create_renderonly(fd, NULL, &cfg);
			if (screen == NULL) {
				sweet_drm_log("sweetgl: freedreno screen creation failed");
				close(fd);
			} else {
				fscreen = calloc(1, sizeof(*fscreen));
				fscreen->screen = screen;
				sweetgl_image_hooks(fscreen);  /* before any context: st checks them at creation */
				sweet_drm_log("sweetgl: screen %s (%s)", screen->get_name(screen),
				    screen->get_vendor(screen));
			}
		}
#endif /* SWEETGL_SOFTPIPE */
	}
	bool ok = fscreen != NULL;
	pthread_mutex_unlock(&init_lock);
	return ok;
}

struct pipe_screen *
sweetgl_screen(void)
{
	return fscreen ? fscreen->screen : NULL;
}

struct sweetgl_ctx *
sweetgl_create(int api, struct sweetgl_ctx *share)
{
	if (!sweetgl_init()) {
		return NULL;
	}
	struct st_context_attribs attribs = {
		.profile = API_OPENGLES2,
		.major = api >= 3 ? 3 : 2,
		.minor = api >= 3 ? 1 : 0,      /* 3.1: glGetTexLevelParameteriv (eagl.c rect textures) */
	};
	enum st_context_error err = ST_CONTEXT_SUCCESS;
	struct st_context *st = st_api_create_context(fscreen, &attribs, &err, share ? share->st : NULL);
	if (st == NULL) {
		sweet_drm_log("sweetgl: GLES %d context failed: %d", attribs.major, err);
		return NULL;
	}
	struct sweetgl_ctx *c = calloc(1, sizeof(*c));
	c->st = st;
	c->api = attribs.major;
	st->frontend_context = c;
	return c;
}

bool
sweetgl_make_current(struct sweetgl_ctx *c)
{
	return st_api_make_current(c ? c->st : NULL, NULL, NULL);
}

void
sweetgl_destroy(struct sweetgl_ctx *c)
{
	if (c == NULL) {
		return;
	}
	if (st_api_get_current() == c->st) {
		st_api_make_current(NULL, NULL, NULL);
	}
	st_destroy_context(c->st);
	free(c);
}

static double
ms_since(uint64_t t0)
{
	mach_timebase_info_data_t tb;
	mach_timebase_info(&tb);
	return (double)(mach_absolute_time() - t0) * tb.numer / tb.denom / 1e6;
}

static GLuint
shader(GLenum type, const char *src)
{
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &src, NULL);
	glCompileShader(s);
	GLint ok = 0;
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[256] = "";
		glGetShaderInfoLog(s, sizeof(log), NULL, log);
		sweet_drm_log("sweetgl: shader compile failed: %s", log);
	}
	return s;
}

/*
 * 256x256 RGBA8 FBO: clear to blue, a red triangle over the lower-left half
 * (vertices (-1,-1) (1,-1) (-1,1)), read back: pixel (32, 32) must be red,
 * (224, 224) blue. Returns true if both are.
 */
bool
sweetgl_selftest(void)
{
	uint64_t t0 = mach_absolute_time();
	struct sweetgl_ctx *c = sweetgl_create(3, NULL);
	if (c == NULL || !sweetgl_make_current(c)) {
		sweet_drm_log("sweetgl: selftest: no context");
		return false;
	}
	double t_ctx = ms_since(t0);
	sweet_drm_log("sweetgl: GL_VERSION %s / GL_RENDERER %s / GLSL %s", glGetString(GL_VERSION),
	    glGetString(GL_RENDERER), glGetString(GL_SHADING_LANGUAGE_VERSION));

	GLuint tex, fbo;
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 256, 256);
	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
	GLenum fbs = glCheckFramebufferStatus(GL_FRAMEBUFFER);

	GLuint prog = glCreateProgram();
	glAttachShader(prog, shader(GL_VERTEX_SHADER,
	    "#version 300 es\nlayout(location = 0) in vec2 p;\nvoid main() { gl_Position = vec4(p, 0.0, 1.0); }\n"));
	glAttachShader(prog, shader(GL_FRAGMENT_SHADER,
	    "#version 300 es\nprecision mediump float;\nout vec4 c;\nvoid main() { c = vec4(1.0, 0.0, 0.0, 1.0); }\n"));
	glLinkProgram(prog);
	GLint linked = 0;
	glGetProgramiv(prog, GL_LINK_STATUS, &linked);
	glUseProgram(prog);

	static const float tri[] = {-1, -1, 1, -1, -1, 1};
	GLuint vbo;
	glGenBuffers(1, &vbo);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(tri), tri, GL_STATIC_DRAW);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);

	uint64_t t1 = mach_absolute_time();
	glViewport(0, 0, 256, 256);
	glClearColor(0, 0, 1, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	static uint8_t px[256 * 256 * 4];
	glReadPixels(0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, px);
	double t_draw = ms_since(t1);
	GLenum err = glGetError();

	const uint8_t *a = &px[(32 * 256 + 32) * 4], *b = &px[(224 * 256 + 224) * 4];
	bool ok = fbs == GL_FRAMEBUFFER_COMPLETE && linked && err == GL_NO_ERROR &&
	    a[0] == 255 && a[1] == 0 && a[2] == 0 && a[3] == 255 &&
	    b[0] == 0 && b[1] == 0 && b[2] == 255 && b[3] == 255;
	sweet_drm_log("sweetgl: selftest fbo %x linked %d err %x px(32,32) %02x%02x%02x%02x px(224,224) %02x%02x%02x%02x "
	    "context %.1f ms draw+readback %.2f ms -> %s",
	    fbs, linked, err, a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3], t_ctx, t_draw,
	    ok ? "MESA GLES ON THE ADRENO WORKS" : "WRONG");

	/* second frame timing, without compile and allocation */
	uint64_t t2 = mach_absolute_time();
	glClear(GL_COLOR_BUFFER_BIT);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	glFinish();
	sweet_drm_log("sweetgl: second frame clear+draw+finish %.2f ms", ms_since(t2));

	sweetgl_make_current(NULL);
	sweetgl_destroy(c);
	return ok;
}

static void *
selftest_thread(void *arg)
{
	(void)arg;
	/* the GPU service comes up during boot: retry for 2 minutes */
	for (int i = 0; i < 120 && !sweetgl_init(); i++) {
		sleep(1);
	}
	if (!sweetgl_init()) {
		sweet_drm_log("sweetgl: selftest: no GPU after 2 minutes");
		return NULL;
	}
	sweetgl_selftest();
	return NULL;
}

void sweetgl_layerdump_start(void);
void sweetgl_vibrant_fill_install(void);

/*
 * Debug settings without boot-args: /private/var/mobile/gpu/sweetgl-env, one NAME=VALUE per line (# comments),
 * set in backboardd's environment at load unless already set (e.g. SWEET_PANTHOR_DEBUG=1, PAN_MESA_DEBUG=sync,
 * MESA_LOG_FILE=/private/var/tmp/sweetgl/mesa.log, SWEETGL_GPU_FAILURE=continue).
 */
#define SWEETGL_ENV_FILE "/private/var/mobile/gpu/sweetgl-env"
static void
sweetgl_env_file(void)
{
	int fd = open(SWEETGL_ENV_FILE, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return;
	}
	char buf[2048];
	ssize_t n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0) {
		return;
	}
	buf[n] = 0;
	for (char *line = buf, *next; line != NULL && *line; line = next) {
		next = strchr(line, '\n');
		if (next != NULL) {
			*next++ = 0;
		}
		size_t l = strlen(line);
		while (l > 0 && (line[l - 1] == '\r' || line[l - 1] == ' ')) {
			line[--l] = 0;
		}
		char *eq = strchr(line, '=');
		if (line[0] == '#' || eq == NULL || eq == line) {
			continue;
		}
		*eq = 0;
		int had = getenv(line) != NULL;
		setenv(line, eq + 1, 0);
		sweet_drm_log("sweetgl: %s: %s=%s%s", SWEETGL_ENV_FILE, line, eq + 1, had ? " (already set: kept)" : "");
	}
}

__attribute__((constructor)) static void
sweetgl_load(void)
{
	if (strncmp(getprogname(), "sweetgl-", 8) == 0) {
		return;                 /* test programs (sweetgl-pan-test) drive it themselves */
	}
	if (strcmp(getprogname(), "backboardd") == 0) {
		sweetgl_env_file();
	}
	if (strcmp(getprogname(), "SpringBoard") == 0) {
		sweetgl_vibrant_fill_install();
		const char *d = getenv("SWEETGL_LAYERDUMP");
		if (d && d[0] == '1') {
			sweetgl_layerdump_start();
		}
		return;
	}
	sweetgl_eagl_install();
	const char *t = getenv("SWEETGL_TEST");
	if (t && t[0] == '1') {
		pthread_t th;
		pthread_create(&th, NULL, selftest_thread, NULL);
		pthread_detach(th);
	}
}
