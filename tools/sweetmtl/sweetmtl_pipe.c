/*
 * SweetMetal's GPU side on Mesa gallium panfrost. See sweetmtl_pipe.h.
 *
 * Choices:
 *  - multisampled textures are made single-sampled, and a render pass that resolves draws straight into
 *    the resolve texture (VectorKit: 4x MSAA color + depth resolved into the drawable);
 *  - shaders reach [[buffer(n)]] by GPU address (constant buffer 0 holds the stage's address table, see
 *    sweetmtl_air.h); setBytes data goes to a transient pool of persistent buffers;
 *  - every render pass ends with a flush (raw-address reads are invisible to panfrost's batch tracking, so
 *    passes must reach the GPU in order); a command list ends with a flush and a fence the completion thread
 *    waits for before it reports the list scheduled and completed;
 *  - drawables: IOSurfaces imported in place (xnu 0327 BO_IMPORT); if that is refused, rendered into a
 *    texture of our own and copied into the surface at completion;
 *  - one pipe_context (one GPU group) per process, shared under a lock by the queue thread and the app's
 *    threads (texture uploads and reads, buffer maps): Maps' first test (sweetlog-g2) had a second context's
 *    group stop with the GPU firmware no longer answering, for every process;
 *  - no AFBC (PAN_MESA_DEBUG=noafbc): textures are u-interleaved or linear, so uploads and reads are CPU work
 *    with no GPU blits (an AFBC texture upload is a staging blit per level);
 *  - after a GPU failure: /private/var/tmp/sweetmtl-off, and the process aborts; the next start records only.
 */
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <mach/vm_page_size.h>
#include <IOSurface/IOSurfaceRef.h>

#include "pipe/p_context.h"
#include "pipe/p_defines.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "frontend/winsys_handle.h"
#include "util/driconf.h"
#include "util/format/u_format.h"
#include "util/os_time.h"
#include "util/box.h"
#include "util/u_gen_mipmap.h"
#include "util/u_inlines.h"
#include "util/u_sampler.h"
#include "util/xmlconfig.h"
#include "compiler/nir/nir.h"
#include "panfrost/drm/panfrost_drm_public.h"
#include "renderonly/renderonly.h"
#include "drm-uapi/drm_fourcc.h"

#include "sweetmtl_pipe.h"

int sweet_panthor_open(void);
int sweet_panthor_import_iosurface(uint32_t surface_id, uint64_t map, uint32_t *handle, uint64_t *size);
int sweet_panthor_handle_fd(uint32_t handle);
void sweet_panthor_surface_written(uint32_t surface_id);
uint64_t sweet_panthor_bo_va(uint32_t handle);

/* ------------------------------------------------------------------------------------------------ logging */

/* lines start with "sweetmtl": the kernel copies those from any process into its log (xnu 0333) */
void
smtl_log(const char *fmt, ...)
{
	static int fd = -1;
	if (fd < 0) {
		fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
	}
	char line[240];
	int n = snprintf(line, sizeof(line), "sweetmtl: ");
	va_list ap;
	va_start(ap, fmt);
	n += vsnprintf(line + n, sizeof(line) - n - 1, fmt, ap);
	va_end(ap);
	if (n > (int)sizeof(line) - 2) {
		n = sizeof(line) - 2;
	}
	line[n++] = '\n';
	(void)write(fd, line, n);
	const char *e = getenv("SWEETMTL_STDERR");
	if ((e && e[0] == '1') || strcmp(getprogname(), "sweetmtl-test") == 0) {
		(void)write(2, line, n);
	}
}

/* sweet_panthor.c (the panthor ioctls over SweetMali) logs through these */
void sweet_drm_log(const char *fmt, ...);
void
sweet_drm_log(const char *fmt, ...)
{
	char buf[220];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	smtl_log("%s", buf);
}

#define SWEETMTL_OFF_FILE "/private/var/tmp/sweetmtl-off"
/*
 * Diagnostics (files the user creates; read once per process): one command list logged in detail, the depth
 * test or the stencil test off.
 */
#define SWEETMTL_DUMP_FILE "/var/mobile/gpu/sweetmtl-framedump"
#define SWEETMTL_NODEPTH_FILE "/var/mobile/gpu/sweetmtl-nodepth"
#define SWEETMTL_NOSTENCIL_FILE "/var/mobile/gpu/sweetmtl-nostencil"
#define SWEETMTL_NOCULL_FILE "/var/mobile/gpu/sweetmtl-nocull"
#define SWEETMTL_FLIPWINDING_FILE "/var/mobile/gpu/sweetmtl-flipwinding"

void sweetgl_gpu_failed(const char *why);
void
sweetgl_gpu_failed(const char *why)
{
	/* a GPU job that never finished: this process cannot draw any more; the next start records only */
	int fd = open(SWEETMTL_OFF_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
	if (fd >= 0) {
		(void)write(fd, why, strlen(why));
		(void)write(fd, "\n", 1);
		close(fd);
	}
	smtl_log("GPU FAILURE in %s: %s; %s %s, abort (delete it to use the GPU again)", getprogname(), why, SWEETMTL_OFF_FILE,
		 fd >= 0 ? "written" : "NOT writable");
	abort();
}

/* panfrost links these from renderonly.c; without a KMS device they are never called */
void
renderonly_scanout_destroy(struct renderonly_scanout *scanout, struct renderonly *ro)
{
	(void)scanout;
	(void)ro;
}

struct renderonly_scanout *
renderonly_create_gpu_import_for_resource(struct pipe_resource *rsc, struct renderonly *ro, struct winsys_handle *out_handle)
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

/* ------------------------------------------------------------------------------------------------ objects */

struct smtl_res {
	_Atomic int refs;
	struct smtl_dev *dev;
	struct pipe_resource *res;
	bool buffer;
	void *cpu;
	struct pipe_transfer *xfer;
	uint64_t gpu;
	size_t size;
	enum pipe_format format;	/* views: their own */
	unsigned swizzle;		/* MTLTextureSwizzleChannels packed r|g<<8|b<<16|a<<24, 0 = identity */
	struct smtl_res *parent;
	IOSurfaceRef surface;		/* drawables */
	uint32_t surface_id;
	bool shadow;			/* rendered here, copied into the surface at completion */
	struct pipe_sampler_view *view;	/* the queue thread's */
};

struct smtl_smp {
	struct pipe_sampler_state st;
	void *cso;
};

struct smtl_dsa {
	struct pipe_depth_stencil_alpha_state st;
	void *cso;
};

struct smtl_stage {
	nir_shader *nir;		/* until the queue thread makes the CSO (which takes it) */
	void *cso;
	struct sweetmtl_shader_info info;
	struct smtl_res *constdata;
	struct smtl_smp *csamp[8];
};

struct smtl_pso {
	struct smtl_dev *dev;
	struct smtl_stage vs, fs;
	struct pipe_blend_state blend;
	void *blend_cso;
	struct pipe_vertex_element ve[32];
	unsigned nve;
	void *ve_cso;
	unsigned nvb;
	unsigned vb_buffer[32];		/* gallium vertex buffer slot -> Metal buffer index */
	char label[64];
	char name[64];			/* the vertex function's */
	unsigned dumped;		/* frame dump: the dump its first draw was logged in */
};

struct pool_chunk {
	struct smtl_res *buf;
	size_t used;
	struct pool_chunk *next;
};

enum cmd_type {
	C_RENDER_BEGIN = 1,
	C_RENDER_END,
	C_PSO,
	C_DSA,
	C_BUFFER,
	C_BUFFER_OFFSET,
	C_TEXTURE,
	C_SAMPLER,
	C_VIEWPORT,
	C_SCISSOR,
	C_CULL,
	C_WINDING,
	C_FILL,
	C_DEPTH_BIAS,
	C_DEPTH_CLIP,
	C_BLEND_COLOR,
	C_STENCIL_REF,
	C_DRAW,
	C_DRAW_INDEXED,
	C_COPY_BUFFER,
	C_COPY_BUFFER_TEXTURE,
	C_COPY_TEXTURE,
	C_FILL_BUFFER,
	C_MIPMAPS,
};

struct cmd {
	uint32_t type, size; /* size of the whole record */
};

struct smtl_cmds {
	struct smtl_dev *dev;
	uint8_t *data;
	size_t len, cap;
	struct smtl_res **refs;	/* held until completion */
	unsigned nrefs, caprefs;
	struct pool_chunk *chunks;	/* transient data */
	struct smtl_res *surfaces[8];	/* drawables written */
	unsigned nsurfaces;
	void (*scheduled)(void *);
	void (*done)(void *, int);
	void *user;
	struct pipe_fence_handle *fence;
	int status;
	unsigned draws, passes;
	struct smtl_cmds *next;
};

struct smtl_dev {
	struct pipe_screen *screen;
	struct pipe_context *ctx;	/* the only context: the queue thread's and the app threads', under aux_lock */
	struct pipe_context *aux;	/* = ctx */
	pthread_mutex_t aux_lock;
	pthread_mutex_t qlock;
	pthread_cond_t qcond, dcond;
	struct smtl_cmds *qhead, *qtail, *dhead, *dtail;
	pthread_mutex_t plock;		/* transient pool, garbage */
	struct pool_chunk *free_chunks;
	struct pipe_sampler_view **garbage;
	unsigned ngarbage, capgarbage;
	/*
	 * Memoryless textures (Metal: tile memory only, never kept past their pass): one resource per shape,
	 * shared. VectorKit makes a 4x color + D32F_S8 pair per frame; each was 4-5 MB of new GPU memory
	 * (sweetlog-g6: ~1300 buffers per 10 s, kernel_task 44% of a core zeroing and mapping them). Passes run
	 * one after another, and a memoryless attachment is cleared or undefined when its pass begins.
	 */
	pthread_mutex_t mlock;
	struct pipe_resource *memoryless[16];
	struct pipe_resource memoryless_key[16];	/* the template each was made from */
	unsigned nmemoryless;
	char name[64];
};

static driOptionCache opt_info, opts;
static const driOptionDescription sweetmtl_driconf[] = {
#include "pipe-loader/driinfo_gallium.h"
#include "panfrost/driinfo_panfrost.h"
};

/* ------------------------------------------------------------------------------------------------ formats */

static const struct {
	unsigned mtl;
	enum pipe_format pf;
} formats[] = {
	{1, PIPE_FORMAT_A8_UNORM},
	{10, PIPE_FORMAT_R8_UNORM},
	{11, PIPE_FORMAT_R8_SRGB},
	{12, PIPE_FORMAT_R8_SNORM},
	{13, PIPE_FORMAT_R8_UINT},
	{14, PIPE_FORMAT_R8_SINT},
	{20, PIPE_FORMAT_R16_UNORM},
	{22, PIPE_FORMAT_R16_SNORM},
	{23, PIPE_FORMAT_R16_UINT},
	{24, PIPE_FORMAT_R16_SINT},
	{25, PIPE_FORMAT_R16_FLOAT},
	{30, PIPE_FORMAT_R8G8_UNORM},
	{31, PIPE_FORMAT_R8G8_SRGB},
	{32, PIPE_FORMAT_R8G8_SNORM},
	{33, PIPE_FORMAT_R8G8_UINT},
	{34, PIPE_FORMAT_R8G8_SINT},
	{40, PIPE_FORMAT_B5G6R5_UNORM},
	{41, PIPE_FORMAT_A1B5G5R5_UNORM}, /* A1BGR5: R in the high bits */
	{42, PIPE_FORMAT_A4B4G4R4_UNORM}, /* ABGR4 */
	{43, PIPE_FORMAT_B5G5R5A1_UNORM}, /* BGR5A1: A in the high bit */
	{53, PIPE_FORMAT_R32_UINT},
	{54, PIPE_FORMAT_R32_SINT},
	{55, PIPE_FORMAT_R32_FLOAT},
	{60, PIPE_FORMAT_R16G16_UNORM},
	{62, PIPE_FORMAT_R16G16_SNORM},
	{63, PIPE_FORMAT_R16G16_UINT},
	{64, PIPE_FORMAT_R16G16_SINT},
	{65, PIPE_FORMAT_R16G16_FLOAT},
	{70, PIPE_FORMAT_R8G8B8A8_UNORM},
	{71, PIPE_FORMAT_R8G8B8A8_SRGB},
	{72, PIPE_FORMAT_R8G8B8A8_SNORM},
	{73, PIPE_FORMAT_R8G8B8A8_UINT},
	{74, PIPE_FORMAT_R8G8B8A8_SINT},
	{80, PIPE_FORMAT_B8G8R8A8_UNORM},
	{81, PIPE_FORMAT_B8G8R8A8_SRGB},
	{90, PIPE_FORMAT_R10G10B10A2_UNORM},
	{91, PIPE_FORMAT_R10G10B10A2_UINT},
	{92, PIPE_FORMAT_R11G11B10_FLOAT},
	{93, PIPE_FORMAT_R9G9B9E5_FLOAT},
	{94, PIPE_FORMAT_B10G10R10A2_UNORM},
	{103, PIPE_FORMAT_R32G32_UINT},
	{104, PIPE_FORMAT_R32G32_SINT},
	{105, PIPE_FORMAT_R32G32_FLOAT},
	{110, PIPE_FORMAT_R16G16B16A16_UNORM},
	{112, PIPE_FORMAT_R16G16B16A16_SNORM},
	{113, PIPE_FORMAT_R16G16B16A16_UINT},
	{114, PIPE_FORMAT_R16G16B16A16_SINT},
	{115, PIPE_FORMAT_R16G16B16A16_FLOAT},
	{123, PIPE_FORMAT_R32G32B32A32_UINT},
	{124, PIPE_FORMAT_R32G32B32A32_SINT},
	{125, PIPE_FORMAT_R32G32B32A32_FLOAT},
	{170, PIPE_FORMAT_ETC2_R11_UNORM},
	{172, PIPE_FORMAT_ETC2_R11_SNORM},
	{174, PIPE_FORMAT_ETC2_RG11_UNORM},
	{176, PIPE_FORMAT_ETC2_RG11_SNORM},
	{178, PIPE_FORMAT_ETC2_RGBA8},
	{179, PIPE_FORMAT_ETC2_SRGBA8},
	{180, PIPE_FORMAT_ETC2_RGB8},
	{181, PIPE_FORMAT_ETC2_SRGB8},
	{182, PIPE_FORMAT_ETC2_RGB8A1},
	{183, PIPE_FORMAT_ETC2_SRGB8A1},
	{186, PIPE_FORMAT_ASTC_4x4_SRGB},
	{187, PIPE_FORMAT_ASTC_5x4_SRGB},
	{188, PIPE_FORMAT_ASTC_5x5_SRGB},
	{189, PIPE_FORMAT_ASTC_6x5_SRGB},
	{190, PIPE_FORMAT_ASTC_6x6_SRGB},
	{192, PIPE_FORMAT_ASTC_8x5_SRGB},
	{193, PIPE_FORMAT_ASTC_8x6_SRGB},
	{194, PIPE_FORMAT_ASTC_8x8_SRGB},
	{204, PIPE_FORMAT_ASTC_4x4},
	{205, PIPE_FORMAT_ASTC_5x4},
	{206, PIPE_FORMAT_ASTC_5x5},
	{207, PIPE_FORMAT_ASTC_6x5},
	{208, PIPE_FORMAT_ASTC_6x6},
	{210, PIPE_FORMAT_ASTC_8x5},
	{211, PIPE_FORMAT_ASTC_8x6},
	{212, PIPE_FORMAT_ASTC_8x8},
	{250, PIPE_FORMAT_Z16_UNORM},
	{252, PIPE_FORMAT_Z32_FLOAT},
	{253, PIPE_FORMAT_S8_UINT},
	{255, PIPE_FORMAT_Z24_UNORM_S8_UINT},
	{260, PIPE_FORMAT_Z32_FLOAT_S8X24_UINT},
	{261, PIPE_FORMAT_X32_S8X24_UINT},
	{262, PIPE_FORMAT_X24S8_UINT},
};

static enum pipe_format
pf_of(unsigned mtl)
{
	for (size_t i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
		if (formats[i].mtl == mtl) {
			return formats[i].pf;
		}
	}
	return PIPE_FORMAT_NONE;
}

bool
smtl_format_supported(unsigned mtl)
{
	return pf_of(mtl) != PIPE_FORMAT_NONE;
}

static enum pipe_format
vf_of(unsigned v)
{
	switch (v) {
	case 1: return PIPE_FORMAT_R8G8_UINT;
	case 2: return PIPE_FORMAT_R8G8B8_UINT;
	case 3: return PIPE_FORMAT_R8G8B8A8_UINT;
	case 4: return PIPE_FORMAT_R8G8_SINT;
	case 5: return PIPE_FORMAT_R8G8B8_SINT;
	case 6: return PIPE_FORMAT_R8G8B8A8_SINT;
	case 7: return PIPE_FORMAT_R8G8_UNORM;
	case 8: return PIPE_FORMAT_R8G8B8_UNORM;
	case 9: return PIPE_FORMAT_R8G8B8A8_UNORM;
	case 10: return PIPE_FORMAT_R8G8_SNORM;
	case 11: return PIPE_FORMAT_R8G8B8_SNORM;
	case 12: return PIPE_FORMAT_R8G8B8A8_SNORM;
	case 13: return PIPE_FORMAT_R16G16_UINT;
	case 14: return PIPE_FORMAT_R16G16B16_UINT;
	case 15: return PIPE_FORMAT_R16G16B16A16_UINT;
	case 16: return PIPE_FORMAT_R16G16_SINT;
	case 17: return PIPE_FORMAT_R16G16B16_SINT;
	case 18: return PIPE_FORMAT_R16G16B16A16_SINT;
	case 19: return PIPE_FORMAT_R16G16_UNORM;
	case 20: return PIPE_FORMAT_R16G16B16_UNORM;
	case 21: return PIPE_FORMAT_R16G16B16A16_UNORM;
	case 22: return PIPE_FORMAT_R16G16_SNORM;
	case 23: return PIPE_FORMAT_R16G16B16_SNORM;
	case 24: return PIPE_FORMAT_R16G16B16A16_SNORM;
	case 25: return PIPE_FORMAT_R16G16_FLOAT;
	case 26: return PIPE_FORMAT_R16G16B16_FLOAT;
	case 27: return PIPE_FORMAT_R16G16B16A16_FLOAT;
	case 28: return PIPE_FORMAT_R32_FLOAT;
	case 29: return PIPE_FORMAT_R32G32_FLOAT;
	case 30: return PIPE_FORMAT_R32G32B32_FLOAT;
	case 31: return PIPE_FORMAT_R32G32B32A32_FLOAT;
	case 32: return PIPE_FORMAT_R32_SINT;
	case 33: return PIPE_FORMAT_R32G32_SINT;
	case 34: return PIPE_FORMAT_R32G32B32_SINT;
	case 35: return PIPE_FORMAT_R32G32B32A32_SINT;
	case 36: return PIPE_FORMAT_R32_UINT;
	case 37: return PIPE_FORMAT_R32G32_UINT;
	case 38: return PIPE_FORMAT_R32G32B32_UINT;
	case 39: return PIPE_FORMAT_R32G32B32A32_UINT;
	case 40: return PIPE_FORMAT_R10G10B10A2_SNORM;
	case 41: return PIPE_FORMAT_R10G10B10A2_UNORM;
	case 42: return PIPE_FORMAT_B8G8R8A8_UNORM;
	case 45: return PIPE_FORMAT_R8_UINT;
	case 46: return PIPE_FORMAT_R8_SINT;
	case 47: return PIPE_FORMAT_R8_UNORM;
	case 48: return PIPE_FORMAT_R8_SNORM;
	case 49: return PIPE_FORMAT_R16_UINT;
	case 50: return PIPE_FORMAT_R16_SINT;
	case 51: return PIPE_FORMAT_R16_UNORM;
	case 52: return PIPE_FORMAT_R16_SNORM;
	case 53: return PIPE_FORMAT_R16_FLOAT;
	case 54: return PIPE_FORMAT_R11G11B10_FLOAT;
	case 55: return PIPE_FORMAT_R9G9B9E5_FLOAT;
	default: return PIPE_FORMAT_NONE;
	}
}

static unsigned
blendfactor(unsigned f)
{
	static const unsigned map[] = {
		PIPE_BLENDFACTOR_ZERO, PIPE_BLENDFACTOR_ONE, PIPE_BLENDFACTOR_SRC_COLOR, PIPE_BLENDFACTOR_INV_SRC_COLOR,
		PIPE_BLENDFACTOR_SRC_ALPHA, PIPE_BLENDFACTOR_INV_SRC_ALPHA, PIPE_BLENDFACTOR_DST_COLOR,
		PIPE_BLENDFACTOR_INV_DST_COLOR, PIPE_BLENDFACTOR_DST_ALPHA, PIPE_BLENDFACTOR_INV_DST_ALPHA,
		PIPE_BLENDFACTOR_SRC_ALPHA_SATURATE, PIPE_BLENDFACTOR_CONST_COLOR, PIPE_BLENDFACTOR_INV_CONST_COLOR,
		PIPE_BLENDFACTOR_CONST_ALPHA, PIPE_BLENDFACTOR_INV_CONST_ALPHA, PIPE_BLENDFACTOR_SRC1_COLOR,
		PIPE_BLENDFACTOR_INV_SRC1_COLOR, PIPE_BLENDFACTOR_SRC1_ALPHA, PIPE_BLENDFACTOR_INV_SRC1_ALPHA,
	};
	return f < sizeof(map) / sizeof(map[0]) ? map[f] : PIPE_BLENDFACTOR_ONE;
}

static unsigned
blendop(unsigned o)
{
	static const unsigned map[] = {PIPE_BLEND_ADD, PIPE_BLEND_SUBTRACT, PIPE_BLEND_REVERSE_SUBTRACT, PIPE_BLEND_MIN, PIPE_BLEND_MAX};
	return o < 5 ? map[o] : PIPE_BLEND_ADD;
}

static unsigned
stencilop(unsigned o)
{
	static const unsigned map[] = {PIPE_STENCIL_OP_KEEP, PIPE_STENCIL_OP_ZERO, PIPE_STENCIL_OP_REPLACE, PIPE_STENCIL_OP_INCR,
				       PIPE_STENCIL_OP_DECR, PIPE_STENCIL_OP_INVERT, PIPE_STENCIL_OP_INCR_WRAP, PIPE_STENCIL_OP_DECR_WRAP};
	return o < 8 ? map[o] : PIPE_STENCIL_OP_KEEP;
}

static unsigned
wrap(unsigned a)
{
	switch (a) {
	case 1: return PIPE_TEX_WRAP_MIRROR_CLAMP_TO_EDGE;
	case 2: return PIPE_TEX_WRAP_REPEAT;
	case 3: return PIPE_TEX_WRAP_MIRROR_REPEAT;
	case 4:
	case 5: return PIPE_TEX_WRAP_CLAMP_TO_BORDER;
	default: return PIPE_TEX_WRAP_CLAMP_TO_EDGE;
	}
}

static unsigned
prim(unsigned p)
{
	switch (p) {
	case 0: return MESA_PRIM_POINTS;
	case 1: return MESA_PRIM_LINES;
	case 2: return MESA_PRIM_LINE_STRIP;
	case 4: return MESA_PRIM_TRIANGLE_STRIP;
	default: return MESA_PRIM_TRIANGLES;
	}
}

/* ------------------------------------------------------------------------------------------------ device */

static void *queue_thread(void *arg);
static void *done_thread(void *arg);

struct smtl_dev *
smtl_dev_create(char *err, size_t errsize)
{
	if (access(SWEETMTL_OFF_FILE, F_OK) == 0) {
		snprintf(err, errsize, "an earlier GPU failure, %s (delete it to retry)", SWEETMTL_OFF_FILE);
		return NULL;
	}
	int fd = sweet_panthor_open();
	if (fd < 0) {
		snprintf(err, errsize, "no SweetMali GPU service (kernel 0327+, firmware in /var/mobile/gpu?)");
		return NULL;
	}
	/* as backboardd's sweetgl: no fp16 for "mediump"; no AFBC (top of the file) */
	setenv("PAN_MESA_DEBUG", "nofp16,noafbc", 0);
	driParseOptionInfo(&opt_info, sweetmtl_driconf, ARRAY_SIZE(sweetmtl_driconf));
	struct pipe_screen_config cfg = {.options = &opts, .options_info = &opt_info};
	struct pipe_screen *screen = panfrost_drm_screen_create(fd, &cfg);
	if (screen == NULL) {
		snprintf(err, errsize, "panfrost screen creation failed");
		close(fd);
		return NULL;
	}
	struct smtl_dev *d = calloc(1, sizeof(*d));
	d->screen = screen;
	d->ctx = screen->context_create(screen, NULL, 0);
	d->aux = d->ctx;
	if (d->ctx == NULL) {
		snprintf(err, errsize, "panfrost context creation failed");
		free(d);
		return NULL;
	}
	pthread_mutex_init(&d->aux_lock, NULL);
	pthread_mutex_init(&d->qlock, NULL);
	pthread_mutex_init(&d->plock, NULL);
	pthread_mutex_init(&d->mlock, NULL);
	pthread_cond_init(&d->qcond, NULL);
	pthread_cond_init(&d->dcond, NULL);
	snprintf(d->name, sizeof(d->name), "%s", screen->get_name(screen));
	pthread_t t;
	pthread_create(&t, NULL, queue_thread, d);
	pthread_detach(t);
	pthread_create(&t, NULL, done_thread, d);
	pthread_detach(t);
	smtl_log("GPU %s: screen and contexts up", d->name);
	return d;
}

const char *
smtl_dev_name(struct smtl_dev *d)
{
	return d->name;
}

/* ------------------------------------------------------------------------------------------------ resources */

static uint64_t
gpu_address(struct smtl_dev *d, struct pipe_resource *res)
{
	struct winsys_handle wh = {.type = WINSYS_HANDLE_TYPE_KMS};
	if (!d->screen->resource_get_handle(d->screen, NULL, res, &wh, 0)) {
		return 0;
	}
	return sweet_panthor_bo_va(wh.handle) + wh.offset;
}

struct smtl_res *
smtl_buffer_new(struct smtl_dev *d, size_t size)
{
	struct pipe_resource templ = {
		.target = PIPE_BUFFER,
		.format = PIPE_FORMAT_R8_UNORM,
		.width0 = (unsigned)MAX2(size, 16),
		.height0 = 1,
		.depth0 = 1,
		.array_size = 1,
		.usage = PIPE_USAGE_DEFAULT,
		.bind = PIPE_BIND_VERTEX_BUFFER | PIPE_BIND_INDEX_BUFFER | PIPE_BIND_CONSTANT_BUFFER | PIPE_BIND_SHADER_BUFFER |
			PIPE_BIND_SAMPLER_VIEW,
		.flags = PIPE_RESOURCE_FLAG_MAP_PERSISTENT | PIPE_RESOURCE_FLAG_MAP_COHERENT,
	};
	struct pipe_resource *res = d->screen->resource_create(d->screen, &templ);
	if (res == NULL) {
		smtl_log("buffer of %zu bytes: resource_create failed", size);
		return NULL;
	}
	struct smtl_res *r = calloc(1, sizeof(*r));
	r->refs = 1;
	r->dev = d;
	r->res = res;
	r->buffer = true;
	r->size = size;
	pthread_mutex_lock(&d->aux_lock);
	r->cpu = pipe_buffer_map(d->aux, res,
				 PIPE_MAP_READ_WRITE | PIPE_MAP_PERSISTENT | PIPE_MAP_COHERENT | PIPE_MAP_UNSYNCHRONIZED, &r->xfer);
	pthread_mutex_unlock(&d->aux_lock);
	r->gpu = gpu_address(d, res);
	if (r->cpu == NULL || r->gpu == 0) {
		smtl_log("buffer of %zu bytes: map %p gpu %#llx", size, r->cpu, (unsigned long long)r->gpu);
	}
	return r;
}

void *
smtl_res_cpu(struct smtl_res *r)
{
	return r->cpu;
}

uint64_t
smtl_res_gpu(struct smtl_res *r)
{
	return r->gpu;
}

size_t
smtl_res_size(struct smtl_res *r)
{
	return r->size;
}

static enum pipe_texture_target
target_of(unsigned type)
{
	switch (type) {
	case 0: return PIPE_TEXTURE_1D;
	case 1: return PIPE_TEXTURE_1D_ARRAY;
	case 3: return PIPE_TEXTURE_2D_ARRAY;
	case 5: return PIPE_TEXTURE_CUBE;
	case 6: return PIPE_TEXTURE_CUBE_ARRAY;
	case 7: return PIPE_TEXTURE_3D;
	case 8: return PIPE_TEXTURE_2D_ARRAY;
	default: return PIPE_TEXTURE_2D;
	}
}

static unsigned
bind_of(enum pipe_format pf, unsigned usage)
{
	unsigned bind = PIPE_BIND_SAMPLER_VIEW;
	if (usage & 4) {
		bind |= util_format_is_depth_or_stencil(pf) ? PIPE_BIND_DEPTH_STENCIL : PIPE_BIND_RENDER_TARGET;
	}
	if (usage & 2) {
		bind |= PIPE_BIND_SHADER_IMAGE;
	}
	return bind;
}

struct smtl_res *
smtl_texture_new(struct smtl_dev *d, const struct smtl_tex_desc *desc)
{
	enum pipe_format pf = pf_of(desc->format);
	if (pf == PIPE_FORMAT_NONE) {
		smtl_log("texture format %u: no Mali format", desc->format);
		return NULL;
	}
	enum pipe_texture_target target = target_of(desc->type);
	struct pipe_resource templ = {
		.target = target,
		.format = pf,
		.width0 = MAX2(desc->width, 1),
		.height0 = (uint16_t)MAX2(desc->height, 1),
		.depth0 = (uint16_t)(target == PIPE_TEXTURE_3D ? MAX2(desc->depth, 1) : 1),
		.array_size = (uint16_t)(MAX2(desc->array, 1) * (target == PIPE_TEXTURE_CUBE || target == PIPE_TEXTURE_CUBE_ARRAY ? 6 : 1)),
		.last_level = (uint8_t)(MAX2(desc->levels, 1) - 1),
		.nr_samples = 0, /* multisampling: see the top of this file */
		.usage = PIPE_USAGE_DEFAULT,
		.bind = bind_of(pf, desc->usage | (util_format_is_depth_or_stencil(pf) ? 4 : 0)),
	};
	if (!d->screen->is_format_supported(d->screen, pf, target, 0, 0, templ.bind)) {
		/* depth formats are always attachments; drop what the GPU cannot do with this format */
		templ.bind &= ~PIPE_BIND_SHADER_IMAGE;
	}
	struct pipe_resource *res = NULL;
	if (desc->memoryless) {
		pthread_mutex_lock(&d->mlock);
		for (unsigned i = 0; i < d->nmemoryless && res == NULL; i++) {
			const struct pipe_resource *m = &d->memoryless_key[i];
			if (m->target == templ.target && m->format == templ.format && m->width0 == templ.width0 &&
			    m->height0 == templ.height0 && m->depth0 == templ.depth0 && m->array_size == templ.array_size &&
			    m->last_level == templ.last_level && m->bind == templ.bind) {
				pipe_resource_reference(&res, d->memoryless[i]);
			}
		}
		if (res == NULL && d->nmemoryless < ARRAY_SIZE(d->memoryless)) {
			res = d->screen->resource_create(d->screen, &templ);
			if (res != NULL) {
				d->memoryless_key[d->nmemoryless] = templ;
				pipe_resource_reference(&d->memoryless[d->nmemoryless++], res);
				smtl_log("memoryless %ux%u %s: shared resource %u", desc->width, desc->height,
					 util_format_short_name(pf), d->nmemoryless);
			}
		}
		pthread_mutex_unlock(&d->mlock);
	}
	if (res == NULL) {
		res = d->screen->resource_create(d->screen, &templ);
	}
	if (res == NULL) {
		smtl_log("texture %ux%u format %u: resource_create failed", desc->width, desc->height, desc->format);
		return NULL;
	}
	struct smtl_res *r = calloc(1, sizeof(*r));
	r->refs = 1;
	r->dev = d;
	r->res = res;
	r->format = pf;
	return r;
}

struct smtl_res *
smtl_texture_iosurface(struct smtl_dev *d, const struct smtl_tex_desc *desc, void *iosurface, unsigned plane)
{
	IOSurfaceRef s = (IOSurfaceRef)iosurface;
	enum pipe_format pf = pf_of(desc->format);
	if (pf == PIPE_FORMAT_NONE) {
		smtl_log("drawable format %u: no Mali format", desc->format);
		return NULL;
	}
	size_t pitch = IOSurfaceGetBytesPerRowOfPlane(s, plane);
	uint64_t base = (uint64_t)(uintptr_t)IOSurfaceGetBaseAddressOfPlane(s, plane);
	uint32_t handle = 0;
	uint64_t size = 0;
	struct pipe_resource *res = NULL;
	if (pitch % 64 == 0 && sweet_panthor_import_iosurface(IOSurfaceGetID(s), (uint64_t)(uintptr_t)IOSurfaceGetBaseAddress(s), &handle,
							      &size) == 0) {
		struct pipe_resource templ = {
			.target = PIPE_TEXTURE_2D,
			.format = pf,
			.width0 = desc->width,
			.height0 = (uint16_t)desc->height,
			.depth0 = 1,
			.array_size = 1,
			.bind = PIPE_BIND_SAMPLER_VIEW | PIPE_BIND_RENDER_TARGET | PIPE_BIND_SHARED,
		};
		int prime = sweet_panthor_handle_fd(handle);
		struct winsys_handle wh = {
			.type = WINSYS_HANDLE_TYPE_FD,
			.handle = (unsigned)prime,
			.stride = (unsigned)pitch,
			.offset = (unsigned)(base & vm_page_mask),
			.format = pf,
			.modifier = DRM_FORMAT_MOD_LINEAR,
		};
		res = d->screen->resource_from_handle(d->screen, &templ, &wh, PIPE_HANDLE_USAGE_FRAMEBUFFER_WRITE);
		if (prime >= 0) {
			close(prime);
		}
	}
	struct smtl_res *r = NULL;
	if (res != NULL) {
		r = calloc(1, sizeof(*r));
		r->refs = 1;
		r->dev = d;
		r->res = res;
		r->format = pf;
	} else {
		/* rendered into a texture of our own, copied into the surface at completion */
		struct smtl_tex_desc td = *desc;
		td.usage |= 4;
		r = smtl_texture_new(d, &td);
		if (r == NULL) {
			return NULL;
		}
		r->shadow = true;
		static int logged;
		if (logged++ < 3) {
			smtl_log("drawable IOSurface %u (pitch %zu): not imported, rendered aside and copied", IOSurfaceGetID(s), pitch);
		}
	}
	r->surface = (IOSurfaceRef)CFRetain(s);
	r->surface_id = IOSurfaceGetID(s);
	return r;
}

struct smtl_res *
smtl_texture_view(struct smtl_res *parent, unsigned format, unsigned swizzle)
{
	struct smtl_res *r = calloc(1, sizeof(*r));
	r->refs = 1;
	r->dev = parent->dev;
	pipe_resource_reference(&r->res, parent->res);
	enum pipe_format pf = pf_of(format);
	r->format = pf != PIPE_FORMAT_NONE ? pf : parent->format;
	r->swizzle = swizzle;
	smtl_res_ref(parent);
	r->parent = parent;
	return r;
}

void
smtl_res_ref(struct smtl_res *r)
{
	if (r) {
		atomic_fetch_add(&r->refs, 1);
	}
}

void
smtl_res_unref(struct smtl_res *r)
{
	if (r == NULL || atomic_fetch_sub(&r->refs, 1) != 1) {
		return;
	}
	struct smtl_dev *d = r->dev;
	if (r->view) {
		/* sampler views belong to the queue thread's context: it releases them */
		pthread_mutex_lock(&d->plock);
		if (d->ngarbage == d->capgarbage) {
			d->capgarbage = MAX2(64, d->capgarbage * 2);
			d->garbage = realloc(d->garbage, sizeof(*d->garbage) * d->capgarbage);
		}
		d->garbage[d->ngarbage++] = r->view;
		pthread_mutex_unlock(&d->plock);
	}
	if (r->xfer) {
		pthread_mutex_lock(&d->aux_lock);
		pipe_buffer_unmap(d->aux, r->xfer);
		pthread_mutex_unlock(&d->aux_lock);
	}
	pipe_resource_reference(&r->res, NULL);
	if (r->surface) {
		CFRelease(r->surface);
	}
	smtl_res_unref(r->parent);
	free(r);
}

void
smtl_texture_write(struct smtl_dev *d, struct smtl_res *t, unsigned level, unsigned slice, unsigned x, unsigned y, unsigned z,
		   unsigned w, unsigned h, unsigned depth, const void *data, size_t bpr, size_t bpi)
{
	struct pipe_box box;
	unsigned layer = t->res->target == PIPE_TEXTURE_3D ? z : slice;
	u_box_3d((int)x, (int)y, (int)layer, (int)w, (int)h, (int)MAX2(depth, 1), &box);
	/* the one context orders it before every later command list (panfrost waits for earlier readers) */
	pthread_mutex_lock(&d->aux_lock);
	d->aux->texture_subdata(d->aux, t->res, level, PIPE_MAP_WRITE, &box, data, (unsigned)bpr, (unsigned)(bpi ? bpi : bpr * h));
	d->aux->flush(d->aux, NULL, 0);
	pthread_mutex_unlock(&d->aux_lock);
}

void
smtl_texture_read(struct smtl_dev *d, struct smtl_res *t, unsigned level, unsigned slice, unsigned x, unsigned y, unsigned w,
		  unsigned h, void *data, size_t bpr)
{
	struct pipe_box box;
	u_box_3d((int)x, (int)y, (int)slice, (int)w, (int)h, 1, &box);
	pthread_mutex_lock(&d->aux_lock);
	struct pipe_transfer *xfer = NULL;
	uint8_t *p = d->aux->texture_map(d->aux, t->res, level, PIPE_MAP_READ, &box, &xfer);
	if (p) {
		unsigned bw = util_format_get_blockwidth(t->res->format), bh = util_format_get_blockheight(t->res->format);
		size_t row = util_format_get_stride(t->res->format, w);
		for (unsigned r = 0; r < (h + bh - 1) / bh; r++) {
			memcpy((uint8_t *)data + r * bpr, p + r * xfer->stride, MIN2(row, bpr));
		}
		(void)bw;
		d->aux->texture_unmap(d->aux, xfer);
	}
	pthread_mutex_unlock(&d->aux_lock);
}

/* ------------------------------------------------------------------------------------------------ states */

struct smtl_smp *
smtl_sampler_new(struct smtl_dev *d, const struct smtl_sampler_desc *s)
{
	struct smtl_smp *x = calloc(1, sizeof(*x));
	struct pipe_sampler_state *st = &x->st;
	st->wrap_s = wrap(s->s);
	st->wrap_t = wrap(s->t);
	st->wrap_r = wrap(s->r);
	st->min_img_filter = s->min ? PIPE_TEX_FILTER_LINEAR : PIPE_TEX_FILTER_NEAREST;
	st->mag_img_filter = s->mag ? PIPE_TEX_FILTER_LINEAR : PIPE_TEX_FILTER_NEAREST;
	st->min_mip_filter = s->mip == 0 ? PIPE_TEX_MIPFILTER_NONE : s->mip == 1 ? PIPE_TEX_MIPFILTER_NEAREST : PIPE_TEX_MIPFILTER_LINEAR;
	st->max_anisotropy = s->aniso > 1 ? MIN2(s->aniso, 16) : 0;
	st->min_lod = s->lod_min;
	st->max_lod = MIN2(s->lod_max, 16.0f);
	st->unnormalized_coords = !s->normalized;
	if (s->has_compare) {
		st->compare_mode = PIPE_TEX_COMPARE_R_TO_TEXTURE;
		st->compare_func = s->compare & 7;
	}
	float bc = s->border == 2 ? 1.0f : 0.0f;
	st->border_color.f[0] = st->border_color.f[1] = st->border_color.f[2] = bc;
	st->border_color.f[3] = s->border == 0 ? 0.0f : 1.0f;
	(void)d;
	return x;
}

/*
 * AIR's constexpr sampler (iOS 16): not decoded yet; the shadow-map samplers (compare) are the ones VectorKit
 * declares this way. Linear, clamp to edge, compare less-equal when bit 63 is set (guess, logged).
 */
struct smtl_smp *
smtl_sampler_from_air(struct smtl_dev *d, uint64_t packed)
{
	struct smtl_sampler_desc s = {.min = 1, .mag = 1, .mip = 0, .normalized = true, .lod_max = 16};
	s.has_compare = (packed >> 63) != 0;
	s.compare = 3;
	static int logged;
	if (logged++ < 8) {
		smtl_log("constexpr sampler %#llx: linear, clamp%s (the encoding is not decoded yet)", (unsigned long long)packed,
			 s.has_compare ? ", compare less-equal" : "");
	}
	return smtl_sampler_new(d, &s);
}

void
smtl_sampler_free(struct smtl_smp *s)
{
	(void)s; /* CSOs belong to the queue thread's context: kept */
}

struct smtl_dsa *
smtl_dsa_new(struct smtl_dev *d, const struct smtl_dsa_desc *s)
{
	struct smtl_dsa *x = calloc(1, sizeof(*x));
	struct pipe_depth_stencil_alpha_state *st = &x->st;
	static int nodepth = -1, nostencil = -1;
	if (nodepth < 0) {
		nodepth = access(SWEETMTL_NODEPTH_FILE, F_OK) == 0;
		nostencil = access(SWEETMTL_NOSTENCIL_FILE, F_OK) == 0;
		if (nodepth || nostencil) {
			smtl_log("diagnostics: depth test %s, stencil test %s (%s, %s)", nodepth ? "OFF" : "on", nostencil ? "OFF" : "on",
				 SWEETMTL_NODEPTH_FILE, SWEETMTL_NOSTENCIL_FILE);
		}
	}
	st->depth_enabled = s->depth_func != 7 || s->depth_write;
	st->depth_func = s->depth_func & 7;
	st->depth_writemask = s->depth_write;
	if (s->stencil) {
		const struct smtl_stencil_desc *f[2] = {&s->front, &s->back};
		for (int i = 0; i < 2; i++) {
			st->stencil[i].enabled = 1;
			st->stencil[i].func = f[i]->func & 7;
			st->stencil[i].fail_op = stencilop(f[i]->fail);
			st->stencil[i].zfail_op = stencilop(f[i]->zfail);
			st->stencil[i].zpass_op = stencilop(f[i]->pass);
			st->stencil[i].valuemask = f[i]->read_mask & 0xff;
			st->stencil[i].writemask = f[i]->write_mask & 0xff;
		}
	}
	if (nodepth && st->depth_enabled) {
		st->depth_func = PIPE_FUNC_ALWAYS;
	}
	if (nostencil) {
		st->stencil[0].enabled = st->stencil[1].enabled = 0;
	}
	(void)d;
	return x;
}

void
smtl_dsa_free(struct smtl_dsa *s)
{
	(void)s;
}

/* ------------------------------------------------------------------------------------------------ pipelines */

/*
 * IO lowered the way GL's linker hands shaders to gallium drivers (gl_nir_linker: nir_lower_io_passes with VS
 * inputs renumbered): IO bases sorted by location without holes, so vertex element i feeds the i-th
 * [[attribute]] in attribute order.
 */
static void
lower_io(nir_shader *s)
{
	nir_lower_io_passes(s, true);
	nir_shader_gather_info(s, nir_shader_get_entrypoint(s));
}

static struct nir_shader *
translate(struct smtl_dev *d, const struct smtl_function *f, int stage, const struct sweetmtl_shader_info *vs,
	  struct smtl_stage *out, char *err, size_t errsize)
{
	char e[256];
	nir_shader *s = sweetmtl_air_to_nir(f->bitcode, f->size, f->name, f->fc, f->fc_user, vs, d->screen->nir_options[stage],
					    &out->info, e, sizeof(e));
	if (s == NULL) {
		snprintf(err, errsize, "%s: %s", f->name, e);
		return NULL;
	}
	if (s->info.stage != stage) {
		snprintf(err, errsize, "%s: a %s function where a %s one belongs", f->name, mesa_shader_stage_name(s->info.stage),
			 mesa_shader_stage_name(stage));
		ralloc_free(s);
		return NULL;
	}
	lower_io(s);
	if (out->info.constdata_size) {
		out->constdata = smtl_buffer_new(d, out->info.constdata_size);
		if (out->constdata) {
			memcpy(out->constdata->cpu, out->info.constdata, out->info.constdata_size);
		}
		free(out->info.constdata);
		out->info.constdata = NULL;
	}
	for (unsigned i = 0; i < out->info.nconst_samplers; i++) {
		out->csamp[i] = smtl_sampler_from_air(d, out->info.const_sampler[i]);
	}
	return s;
}

struct smtl_pso *
smtl_pso_new(struct smtl_dev *d, const struct smtl_pso_desc *desc, char *err, size_t errsize)
{
	struct smtl_pso *p = calloc(1, sizeof(*p));
	p->dev = d;
	snprintf(p->label, sizeof(p->label), "%s", desc->label ? desc->label : "");
	snprintf(p->name, sizeof(p->name), "%s", desc->vertex.name ? desc->vertex.name : "?");
	p->vs.nir = translate(d, &desc->vertex, MESA_SHADER_VERTEX, NULL, &p->vs, err, errsize);
	if (p->vs.nir == NULL) {
		free(p);
		return NULL;
	}
	if (desc->fragment.bitcode) {
		p->fs.nir = translate(d, &desc->fragment, MESA_SHADER_FRAGMENT, &p->vs.info, &p->fs, err, errsize);
		if (p->fs.nir == NULL) {
			ralloc_free(p->vs.nir);
			free(p);
			return NULL;
		}
	}
	/* blend */
	unsigned ncol = 0;
	for (unsigned i = 0; i < 8; i++) {
		if (desc->color_format[i] == 0) {
			continue;
		}
		ncol = i + 1;
		const struct smtl_blend_desc *b = &desc->blend[i];
		struct pipe_rt_blend_state *rt = &p->blend.rt[i];
		rt->blend_enable = b->enable;
		rt->rgb_func = blendop(b->rgb_op);
		rt->alpha_func = blendop(b->alpha_op);
		rt->rgb_src_factor = blendfactor(b->rgb_src);
		rt->rgb_dst_factor = blendfactor(b->rgb_dst);
		rt->alpha_src_factor = blendfactor(b->alpha_src);
		rt->alpha_dst_factor = blendfactor(b->alpha_dst);
		/* Metal: red 8, green 4, blue 2, alpha 1 */
		rt->colormask = ((b->write_mask & 8) ? PIPE_MASK_R : 0) | ((b->write_mask & 4) ? PIPE_MASK_G : 0) |
				((b->write_mask & 2) ? PIPE_MASK_B : 0) | ((b->write_mask & 1) ? PIPE_MASK_A : 0);
	}
	p->blend.independent_blend_enable = ncol > 1;
	p->blend.max_rt = ncol ? ncol - 1 : 0;
	p->blend.alpha_to_coverage = desc->alpha_to_coverage;
	/* vertex layout: element i is the i-th [[attribute]] in attribute order (lower_io); Metal buffer indices
	 * become gallium vertex buffer slots */
	int slot_of[31];
	memset(slot_of, -1, sizeof(slot_of));
	for (unsigned a = 0; a < 31; a++) {
		if (!(p->vs.info.vertex_inputs & (1u << a))) {
			continue;
		}
		enum pipe_format vf = vf_of(desc->attr[a].format);
		unsigned b = desc->attr[a].buffer;
		if (vf == PIPE_FORMAT_NONE || b >= 31) {
			snprintf(err, errsize, "%s reads [[attribute(%u)]]: the vertex descriptor gives format %u, buffer %u",
				 desc->vertex.name, a, desc->attr[a].format, b);
			ralloc_free(p->vs.nir);
			if (p->fs.nir) {
				ralloc_free(p->fs.nir);
			}
			free(p);
			return NULL;
		}
		if (slot_of[b] < 0) {
			slot_of[b] = (int)p->nvb;
			p->vb_buffer[p->nvb++] = b;
		}
		struct pipe_vertex_element *ve = &p->ve[p->nve++];
		ve->src_offset = (uint16_t)desc->attr[a].offset;
		ve->vertex_buffer_index = (uint8_t)slot_of[b];
		ve->src_format = vf;
		/* MTLVertexStepFunction: constant 0 (one value for all), per vertex 1, per instance 2 */
		switch (desc->layout[b].step_function) {
		case 0:
			ve->src_stride = 0;
			ve->instance_divisor = 0;
			break;
		case 2:
			ve->src_stride = desc->layout[b].stride;
			ve->instance_divisor = MAX2(desc->layout[b].step_rate, 1);
			break;
		default:
			ve->src_stride = desc->layout[b].stride;
			ve->instance_divisor = 0;
			break;
		}
	}
	{
		char vl[200];
		int k = 0;
		for (unsigned i = 0; i < p->nve && k < (int)sizeof(vl) - 40; i++) {
			const struct pipe_vertex_element *e = &p->ve[i];
			k += snprintf(vl + k, sizeof(vl) - (size_t)k, " %s@%u/b%u/s%u%s", util_format_short_name(e->src_format), e->src_offset,
				      p->vb_buffer[e->vertex_buffer_index], e->src_stride, e->instance_divisor ? "/inst" : "");
		}
		smtl_log("pipeline %s vertex layout:%s", desc->vertex.name, p->nve ? vl : " none");
	}
	smtl_log("pipeline %s / %s: %u varyings, %u vertex attributes in %u buffers, constant data %u + %u bytes",
		 desc->vertex.name, desc->fragment.name ? desc->fragment.name : "-", p->vs.info.nvaryings, util_bitcount(p->vs.info.vertex_inputs),
		 p->nvb, p->vs.info.constdata_size, p->fs.info.constdata_size);
	return p;
}

int
smtl_translate_test(struct smtl_dev *d, const struct smtl_function *f, bool compile, const char *nir_dir, char *msg,
		    size_t msgsize)
{
	struct sweetmtl_shader_info info;
	char e[256];
	int64_t t0 = os_time_get_nano();
	/* the stage comes from the function's metadata; the vertex options are the same as the fragment ones here */
	nir_shader *s = sweetmtl_air_to_nir(f->bitcode, f->size, f->name, f->fc, f->fc_user, NULL,
					    d->screen->nir_options[MESA_SHADER_FRAGMENT], &info, e, sizeof(e));
	int64_t t1 = os_time_get_nano();
	if (s == NULL) {
		snprintf(msg, msgsize, "translation: %s", e);
		return -1;
	}
	free(info.constdata);
	if (s->info.stage == MESA_SHADER_VERTEX || s->info.stage == MESA_SHADER_FRAGMENT) {
		lower_io(s);
	}
	if (nir_dir) {
		char path[512];
		snprintf(path, sizeof(path), "%s/%s.nir", nir_dir, f->name);
		for (char *c = path + strlen(nir_dir) + 1; *c; c++) {
			if (*c == '/' || *c == ':') {
				*c = '_';
			}
		}
		FILE *fp = fopen(path, "w");
		if (fp) {
			nir_print_shader(s, fp);
			fclose(fp);
		}
	}
	unsigned ninstr = 0;
	nir_foreach_function_impl(impl, s) {
		nir_foreach_block(block, impl) {
			nir_foreach_instr(instr, block) {
				ninstr++;
			}
		}
	}
	mesa_shader_stage stage = s->info.stage;
	int64_t t2 = t1;
	if (compile) {
		pthread_mutex_lock(&d->aux_lock);
		struct pipe_context *ctx = d->aux;
		void *cso = NULL;
		if (stage == MESA_SHADER_VERTEX || stage == MESA_SHADER_FRAGMENT) {
			struct pipe_shader_state st = {.type = PIPE_SHADER_IR_NIR, .ir.nir = s};
			cso = stage == MESA_SHADER_VERTEX ? ctx->create_vs_state(ctx, &st) : ctx->create_fs_state(ctx, &st);
			if (cso) {
				(stage == MESA_SHADER_VERTEX ? ctx->delete_vs_state : ctx->delete_fs_state)(ctx, cso);
			}
		} else if (stage == MESA_SHADER_COMPUTE) {
			struct pipe_compute_state st = {.ir_type = PIPE_SHADER_IR_NIR, .prog = s};
			cso = ctx->create_compute_state(ctx, &st);
			if (cso) {
				ctx->delete_compute_state(ctx, cso);
			}
		} else {
			ralloc_free(s);
		}
		pthread_mutex_unlock(&d->aux_lock);
		s = NULL; /* the driver took it */
		t2 = os_time_get_nano();
		if (cso == NULL) {
			snprintf(msg, msgsize, "%s: translated (%u NIR instructions) but the Mali compiler refused it",
				 mesa_shader_stage_name(stage), ninstr);
			return -1;
		}
	} else {
		ralloc_free(s);
	}
	snprintf(msg, msgsize, "%s, %u NIR instructions, buffers %#x textures %#x samplers %#x attributes %#x varyings %u, %.1f + %.1f ms",
		 mesa_shader_stage_name(stage), ninstr, info.buffers, info.textures, info.samplers, info.vertex_inputs,
		 info.nvaryings, (t1 - t0) / 1e6, (t2 - t1) / 1e6);
	return 0;
}

void
smtl_pso_free(struct smtl_pso *p)
{
	(void)p; /* CSOs belong to the queue thread's context: kept */
}

/* ------------------------------------------------------------------------------------------------ recording */

struct smtl_cmds *
smtl_cmds_new(struct smtl_dev *d)
{
	struct smtl_cmds *c = calloc(1, sizeof(*c));
	c->dev = d;
	return c;
}

static void *
rec(struct smtl_cmds *c, enum cmd_type type, size_t size)
{
	size = (size + 7) & ~(size_t)7;
	if (c->len + size > c->cap) {
		c->cap = MAX2(c->cap * 2, c->len + size + 4096);
		c->data = realloc(c->data, c->cap);
	}
	struct cmd *h = (struct cmd *)(c->data + c->len);
	memset(h, 0, size);
	h->type = type;
	h->size = (uint32_t)size;
	c->len += size;
	return h;
}

static void
hold(struct smtl_cmds *c, struct smtl_res *r)
{
	if (r == NULL) {
		return;
	}
	if (c->nrefs == c->caprefs) {
		c->caprefs = MAX2(64, c->caprefs * 2);
		c->refs = realloc(c->refs, sizeof(*c->refs) * c->caprefs);
	}
	smtl_res_ref(r);
	c->refs[c->nrefs++] = r;
}

/* transient memory (setBytes): 1 MiB persistent buffers, back to the pool when the list completes */
static struct smtl_res *
transient(struct smtl_cmds *c, const void *data, size_t size, size_t *offset)
{
	struct smtl_dev *d = c->dev;
	size_t need = (size + 255) & ~(size_t)255;
	struct pool_chunk *k = c->chunks;
	if (k == NULL || k->used + need > k->buf->size) {
		size_t csize = MAX2((size_t)1 << 20, need);
		pthread_mutex_lock(&d->plock);
		struct pool_chunk **pp = &d->free_chunks;
		while (*pp && (*pp)->buf->size < csize) {
			pp = &(*pp)->next;
		}
		k = *pp;
		if (k) {
			*pp = k->next;
		}
		pthread_mutex_unlock(&d->plock);
		if (k == NULL) {
			k = calloc(1, sizeof(*k));
			k->buf = smtl_buffer_new(d, csize);
			if (k->buf == NULL) {
				free(k);
				return NULL;
			}
		}
		k->used = 0;
		k->next = c->chunks;
		c->chunks = k;
	}
	*offset = k->used;
	memcpy((uint8_t *)k->buf->cpu + k->used, data, size);
	k->used += need;
	return k->buf;
}

struct c_pass {
	struct cmd h;
	struct smtl_pass p;
};
struct c_ptr {
	struct cmd h;
	void *p;
};
struct c_bind {
	struct cmd h;
	unsigned stage, index;
	struct smtl_res *r;
	size_t offset;
	void *obj;
};
struct c_vals {
	struct cmd h;
	double v[6];
	unsigned u[4];
};
struct c_draw {
	struct cmd h;
	unsigned prim, start, count, instances, base_instance, index_size;
	int base_vertex;
	struct smtl_res *ib;
	size_t offset;
};
struct c_copy {
	struct cmd h;
	struct smtl_res *src, *dst;
	size_t soff, doff, size, bpr, bpi;
	unsigned w, h_, d, sslice, slevel, sx, sy, sz, dslice, dlevel, dx, dy, dz;
	uint8_t value;
};

void
smtl_cmd_render_begin(struct smtl_cmds *c, const struct smtl_pass *pass)
{
	struct c_pass *x = rec(c, C_RENDER_BEGIN, sizeof(*x));
	x->p = *pass;
	for (int i = 0; i < 8; i++) {
		hold(c, pass->color[i].tex);
		hold(c, pass->color[i].resolve);
		for (int k = 0; k < 2; k++) {
			struct smtl_res *t = k ? pass->color[i].resolve : pass->color[i].tex;
			if (t && t->surface && c->nsurfaces < 8) {
				bool seen = false;
				for (unsigned j = 0; j < c->nsurfaces; j++) {
					seen |= c->surfaces[j] == t;
				}
				if (!seen) {
					c->surfaces[c->nsurfaces++] = t;
				}
			}
		}
	}
	hold(c, pass->depth.tex);
	hold(c, pass->stencil.tex);
	c->passes++;
}

void
smtl_cmd_render_end(struct smtl_cmds *c)
{
	rec(c, C_RENDER_END, sizeof(struct cmd));
}

void
smtl_cmd_pso(struct smtl_cmds *c, struct smtl_pso *p)
{
	struct c_ptr *x = rec(c, C_PSO, sizeof(*x));
	x->p = p;
}

void
smtl_cmd_dsa(struct smtl_cmds *c, struct smtl_dsa *s)
{
	struct c_ptr *x = rec(c, C_DSA, sizeof(*x));
	x->p = s;
}

void
smtl_cmd_buffer(struct smtl_cmds *c, unsigned stage, unsigned index, struct smtl_res *r, size_t offset)
{
	struct c_bind *x = rec(c, C_BUFFER, sizeof(*x));
	x->stage = stage;
	x->index = index;
	x->r = r;
	x->offset = offset;
	hold(c, r);
}

void
smtl_cmd_buffer_offset(struct smtl_cmds *c, unsigned stage, unsigned index, size_t offset)
{
	struct c_bind *x = rec(c, C_BUFFER_OFFSET, sizeof(*x));
	x->stage = stage;
	x->index = index;
	x->offset = offset;
}

void
smtl_cmd_bytes(struct smtl_cmds *c, unsigned stage, unsigned index, const void *data, size_t size)
{
	size_t off = 0;
	struct smtl_res *r = transient(c, data, size, &off);
	if (r) {
		smtl_cmd_buffer(c, stage, index, r, off);
	}
}

void
smtl_cmd_texture(struct smtl_cmds *c, unsigned stage, unsigned index, struct smtl_res *t)
{
	struct c_bind *x = rec(c, C_TEXTURE, sizeof(*x));
	x->stage = stage;
	x->index = index;
	x->r = t;
	hold(c, t);
}

void
smtl_cmd_sampler(struct smtl_cmds *c, unsigned stage, unsigned index, struct smtl_smp *s)
{
	struct c_bind *x = rec(c, C_SAMPLER, sizeof(*x));
	x->stage = stage;
	x->index = index;
	x->obj = s;
}

static struct c_vals *
vals(struct smtl_cmds *c, enum cmd_type t)
{
	return rec(c, t, sizeof(struct c_vals));
}

void
smtl_cmd_viewport(struct smtl_cmds *c, double x, double y, double w, double h, double zn, double zf)
{
	struct c_vals *v = vals(c, C_VIEWPORT);
	v->v[0] = x, v->v[1] = y, v->v[2] = w, v->v[3] = h, v->v[4] = zn, v->v[5] = zf;
}

void
smtl_cmd_scissor(struct smtl_cmds *c, unsigned x, unsigned y, unsigned w, unsigned h)
{
	struct c_vals *v = vals(c, C_SCISSOR);
	v->u[0] = x, v->u[1] = y, v->u[2] = w, v->u[3] = h;
}

void
smtl_cmd_cull(struct smtl_cmds *c, unsigned mode)
{
	vals(c, C_CULL)->u[0] = mode;
}

void
smtl_cmd_winding(struct smtl_cmds *c, unsigned winding)
{
	vals(c, C_WINDING)->u[0] = winding;
}

void
smtl_cmd_fill(struct smtl_cmds *c, unsigned mode)
{
	vals(c, C_FILL)->u[0] = mode;
}

void
smtl_cmd_depth_bias(struct smtl_cmds *c, float bias, float slope, float clamp)
{
	struct c_vals *v = vals(c, C_DEPTH_BIAS);
	v->v[0] = bias, v->v[1] = slope, v->v[2] = clamp;
}

void
smtl_cmd_depth_clip(struct smtl_cmds *c, unsigned mode)
{
	vals(c, C_DEPTH_CLIP)->u[0] = mode;
}

void
smtl_cmd_blend_color(struct smtl_cmds *c, float r, float g, float b, float a)
{
	struct c_vals *v = vals(c, C_BLEND_COLOR);
	v->v[0] = r, v->v[1] = g, v->v[2] = b, v->v[3] = a;
}

void
smtl_cmd_stencil_ref(struct smtl_cmds *c, unsigned front, unsigned back)
{
	struct c_vals *v = vals(c, C_STENCIL_REF);
	v->u[0] = front, v->u[1] = back;
}

void
smtl_cmd_draw(struct smtl_cmds *c, unsigned p, unsigned start, unsigned count, unsigned instances, unsigned base_instance)
{
	struct c_draw *x = rec(c, C_DRAW, sizeof(*x));
	x->prim = p, x->start = start, x->count = count, x->instances = instances, x->base_instance = base_instance;
	c->draws++;
}

void
smtl_cmd_draw_indexed(struct smtl_cmds *c, unsigned p, unsigned count, unsigned index_size, struct smtl_res *ib, size_t offset,
		      unsigned instances, int base_vertex, unsigned base_instance)
{
	struct c_draw *x = rec(c, C_DRAW_INDEXED, sizeof(*x));
	x->prim = p, x->count = count, x->index_size = index_size, x->ib = ib, x->offset = offset;
	x->instances = instances, x->base_vertex = base_vertex, x->base_instance = base_instance;
	hold(c, ib);
	c->draws++;
}

void
smtl_cmd_copy_buffer(struct smtl_cmds *c, struct smtl_res *src, size_t soff, struct smtl_res *dst, size_t doff, size_t size)
{
	struct c_copy *x = rec(c, C_COPY_BUFFER, sizeof(*x));
	x->src = src, x->dst = dst, x->soff = soff, x->doff = doff, x->size = size;
	hold(c, src);
	hold(c, dst);
}

void
smtl_cmd_copy_buffer_to_texture(struct smtl_cmds *c, struct smtl_res *src, size_t soff, size_t bpr, size_t bpi, unsigned w,
				unsigned h, unsigned depth, struct smtl_res *dst, unsigned slice, unsigned level, unsigned x0,
				unsigned y0, unsigned z0)
{
	struct c_copy *x = rec(c, C_COPY_BUFFER_TEXTURE, sizeof(*x));
	x->src = src, x->soff = soff, x->bpr = bpr, x->bpi = bpi, x->w = w, x->h_ = h, x->d = depth;
	x->dst = dst, x->dslice = slice, x->dlevel = level, x->dx = x0, x->dy = y0, x->dz = z0;
	hold(c, src);
	hold(c, dst);
}

void
smtl_cmd_copy_texture(struct smtl_cmds *c, struct smtl_res *src, unsigned sslice, unsigned slevel, unsigned sx, unsigned sy,
		      unsigned sz, unsigned w, unsigned h, unsigned depth, struct smtl_res *dst, unsigned dslice, unsigned dlevel,
		      unsigned dx, unsigned dy, unsigned dz)
{
	struct c_copy *x = rec(c, C_COPY_TEXTURE, sizeof(*x));
	x->src = src, x->sslice = sslice, x->slevel = slevel, x->sx = sx, x->sy = sy, x->sz = sz;
	x->w = w, x->h_ = h, x->d = depth;
	x->dst = dst, x->dslice = dslice, x->dlevel = dlevel, x->dx = dx, x->dy = dy, x->dz = dz;
	hold(c, src);
	hold(c, dst);
}

void
smtl_cmd_fill_buffer(struct smtl_cmds *c, struct smtl_res *r, size_t offset, size_t size, uint8_t value)
{
	struct c_copy *x = rec(c, C_FILL_BUFFER, sizeof(*x));
	x->dst = r, x->doff = offset, x->size = size, x->value = value;
	hold(c, r);
}

void
smtl_cmd_mipmaps(struct smtl_cmds *c, struct smtl_res *t)
{
	struct c_copy *x = rec(c, C_MIPMAPS, sizeof(*x));
	x->dst = t;
	hold(c, t);
}

void
smtl_cmds_free(struct smtl_cmds *c)
{
	for (unsigned i = 0; i < c->nrefs; i++) {
		smtl_res_unref(c->refs[i]);
	}
	struct smtl_dev *d = c->dev;
	pthread_mutex_lock(&d->plock);
	while (c->chunks) {
		struct pool_chunk *k = c->chunks;
		c->chunks = k->next;
		k->next = d->free_chunks;
		d->free_chunks = k;
	}
	pthread_mutex_unlock(&d->plock);
	free(c->refs);
	free(c->data);
	free(c);
}

void
smtl_cmds_commit(struct smtl_cmds *c, void (*scheduled)(void *), void (*done)(void *, int), void *user)
{
	struct smtl_dev *d = c->dev;
	c->scheduled = scheduled;
	c->done = done;
	c->user = user;
	pthread_mutex_lock(&d->qlock);
	if (d->qtail) {
		d->qtail->next = c;
	} else {
		d->qhead = c;
	}
	d->qtail = c;
	pthread_cond_broadcast(&d->qcond);
	pthread_mutex_unlock(&d->qlock);
}

/* ------------------------------------------------------------------------------------------------ replay */

struct rs_cache {
	struct pipe_rasterizer_state st;
	void *cso;
};

struct replay {
	struct smtl_dev *d;
	struct pipe_context *ctx;
	struct smtl_pso *pso;
	struct smtl_dsa *dsa;
	struct {
		struct smtl_res *r;
		size_t off;
	} buf[3][31];
	struct smtl_res *tex[3][32];
	struct smtl_smp *smp[3][16];
	uint64_t cb[3][SWEETMTL_CB0_SIZE / 8];
	struct pipe_rasterizer_state rs;
	struct pipe_viewport_state vp;
	struct pipe_scissor_state sc;
	struct pipe_stencil_ref sref;
	struct pipe_blend_color bc;
	unsigned fbw, fbh;
	struct pipe_framebuffer_state fb;
	bool in_pass;
	/* frame dump */
	bool dumping;
	unsigned dump_draw, dump_pass, dump_pass_draw;
	struct rs_cache rsc[64];
	unsigned nrsc;
	void *bound_vs, *bound_fs, *bound_blend, *bound_ve, *bound_dsa, *bound_rs;
	void *dsa_default;
};

static struct replay R; /* the queue thread's */

static void *
stage_cso(struct replay *r, struct smtl_stage *s, int stage)
{
	if (s->cso == NULL && s->nir != NULL) {
		struct pipe_shader_state st = {.type = PIPE_SHADER_IR_NIR, .ir.nir = s->nir};
		s->nir = NULL; /* the driver owns it now */
		s->cso = stage == MESA_SHADER_VERTEX ? r->ctx->create_vs_state(r->ctx, &st) : r->ctx->create_fs_state(r->ctx, &st);
	}
	return s->cso;
}

static void *
rs_cso(struct replay *r)
{
	for (unsigned i = 0; i < r->nrsc; i++) {
		if (!memcmp(&r->rsc[i].st, &r->rs, sizeof(r->rs))) {
			return r->rsc[i].cso;
		}
	}
	void *cso = r->ctx->create_rasterizer_state(r->ctx, &r->rs);
	if (r->nrsc < 64) {
		r->rsc[r->nrsc++] = (struct rs_cache){r->rs, cso};
	}
	return cso;
}

static struct pipe_sampler_view *
view_of(struct replay *r, struct smtl_res *t)
{
	if (t->view == NULL) {
		struct pipe_sampler_view templ;
		u_sampler_view_default_template(&templ, t->res, t->format);
		if (t->swizzle) {
			static const unsigned sw[] = {PIPE_SWIZZLE_0, PIPE_SWIZZLE_1, PIPE_SWIZZLE_X, PIPE_SWIZZLE_Y, PIPE_SWIZZLE_Z, PIPE_SWIZZLE_W};
			templ.swizzle_r = sw[MIN2(t->swizzle & 0xff, 5)];
			templ.swizzle_g = sw[MIN2((t->swizzle >> 8) & 0xff, 5)];
			templ.swizzle_b = sw[MIN2((t->swizzle >> 16) & 0xff, 5)];
			templ.swizzle_a = sw[MIN2((t->swizzle >> 24) & 0xff, 5)];
		}
		t->view = r->ctx->create_sampler_view(r->ctx, t->res, &templ);
	}
	return t->view;
}

static void
garbage(struct replay *r)
{
	struct smtl_dev *d = r->d;
	pthread_mutex_lock(&d->plock);
	unsigned n = d->ngarbage;
	struct pipe_sampler_view **g = d->garbage;
	d->garbage = NULL;
	d->ngarbage = d->capgarbage = 0;
	pthread_mutex_unlock(&d->plock);
	for (unsigned i = 0; i < n; i++) {
		pipe_sampler_view_reference(&g[i], NULL);
	}
	free(g);
}

static void
pass_begin(struct replay *r, const struct smtl_pass *p)
{
	struct pipe_framebuffer_state fb;
	memset(&fb, 0, sizeof(fb));
	unsigned clear = 0;
	union pipe_color_union cc[8];
	for (unsigned i = 0; i < 8; i++) {
		const struct smtl_attachment *a = &p->color[i];
		struct smtl_res *t = a->tex;
		unsigned level = a->level, slice = a->slice;
		/* a pass that resolves: render into the resolve texture (multisampling is off, top of file) */
		if (a->resolve && (a->store == 2 || a->store == 3)) {
			t = a->resolve;
			level = a->resolve_level;
			slice = a->resolve_slice;
		}
		if (t == NULL) {
			continue;
		}
		fb.cbufs[i].texture = t->res;
		fb.cbufs[i].format = t->res->format;
		fb.cbufs[i].level = level;
		fb.cbufs[i].first_layer = fb.cbufs[i].last_layer = slice;
		fb.nr_cbufs = i + 1;
		fb.width = u_minify(t->res->width0, level);
		fb.height = u_minify(t->res->height0, level);
		if (a->load == 2) {
			clear |= PIPE_CLEAR_COLOR0 << i;
			for (int k = 0; k < 4; k++) {
				cc[i].f[k] = (float)a->clear[k];
			}
		}
	}
	struct smtl_res *z = p->depth.tex ? p->depth.tex : p->stencil.tex;
	if (z) {
		fb.zsbuf.texture = z->res;
		fb.zsbuf.format = z->res->format;
		fb.zsbuf.level = p->depth.tex ? p->depth.level : p->stencil.level;
		fb.zsbuf.first_layer = fb.zsbuf.last_layer = p->depth.tex ? p->depth.slice : p->stencil.slice;
		if (fb.width == 0) {
			fb.width = u_minify(z->res->width0, fb.zsbuf.level);
			fb.height = u_minify(z->res->height0, fb.zsbuf.level);
		}
		if (p->depth.tex && p->depth.load == 2 && util_format_has_depth(util_format_description(z->res->format))) {
			clear |= PIPE_CLEAR_DEPTH;
		}
		if (p->stencil.tex && p->stencil.load == 2 && util_format_has_stencil(util_format_description(z->res->format))) {
			clear |= PIPE_CLEAR_STENCIL;
		}
	}
	r->ctx->set_framebuffer_state(r->ctx, &fb);
	r->fb = fb;
	r->fbw = fb.width;
	r->fbh = fb.height;
	/* clears: per color attachment (each its own color), depth and stencil together */
	for (unsigned i = 0; i < 8; i++) {
		if (clear & (PIPE_CLEAR_COLOR0 << i)) {
			r->ctx->clear(r->ctx, PIPE_CLEAR_COLOR0 << i, 0xffffffffu, 0xff, NULL, &cc[i], 0, 0);
		}
	}
	if (clear & (PIPE_CLEAR_DEPTH | PIPE_CLEAR_STENCIL)) {
		r->ctx->clear(r->ctx, clear & (PIPE_CLEAR_DEPTH | PIPE_CLEAR_STENCIL), 0, 0xff, NULL, &cc[0], p->clear_depth, p->clear_stencil);
	}
	/* Metal's defaults for a new pass */
	r->vp = (struct pipe_viewport_state){
		.scale = {fb.width / 2.0f, -(float)fb.height / 2.0f, 1.0f},
		.translate = {fb.width / 2.0f, fb.height / 2.0f, 0.0f},
		.swizzle_x = PIPE_VIEWPORT_SWIZZLE_POSITIVE_X,
		.swizzle_y = PIPE_VIEWPORT_SWIZZLE_POSITIVE_Y,
		.swizzle_z = PIPE_VIEWPORT_SWIZZLE_POSITIVE_Z,
		.swizzle_w = PIPE_VIEWPORT_SWIZZLE_POSITIVE_W,
	};
	r->sc = (struct pipe_scissor_state){0, 0, (uint16_t)fb.width, (uint16_t)fb.height};
	memset(&r->rs, 0, sizeof(r->rs));
	r->rs.front_ccw = 0;	/* Metal's default winding is clockwise (see C_WINDING) */
	r->rs.cull_face = PIPE_FACE_NONE;
	r->rs.scissor = 1;
	r->rs.half_pixel_center = 1;
	r->rs.clip_halfz = 1;
	r->rs.depth_clip_near = r->rs.depth_clip_far = 1;
	r->rs.point_size_per_vertex = 1;
	r->rs.point_quad_rasterization = 1;
	r->rs.line_width = 1;
	r->rs.point_size = 1;
	r->rs.flatshade_first = 1;	/* Metal: the provoking vertex is the first */
	r->in_pass = true;
}

static void
pass_end(struct replay *r)
{
	/* in order: raw-address reads are invisible to panfrost's batch dependencies */
	r->ctx->flush(r->ctx, NULL, 0);
	r->in_pass = false;
}

static void
bind_stage(struct replay *r, int st, struct smtl_stage *s)
{
	mesa_shader_stage ps = st == 0 ? MESA_SHADER_VERTEX : MESA_SHADER_FRAGMENT;
	uint64_t *cb = r->cb[st];
	uint32_t m = s->info.buffers;
	while (m) {
		int i = u_bit_scan(&m);
		cb[i] = r->buf[st][i].r ? r->buf[st][i].r->gpu + r->buf[st][i].off : 0;
	}
	cb[SWEETMTL_MAX_BUFFERS] = s->constdata ? s->constdata->gpu : 0;
	struct pipe_constant_buffer c = {.buffer_size = SWEETMTL_CB0_SIZE, .user_buffer = cb};
	r->ctx->set_constant_buffer(r->ctx, ps, 0, &c);
	/* textures and samplers */
	struct pipe_sampler_view *views[32];
	unsigned nv = 0;
	for (unsigned i = 0; i < 32; i++) {
		views[i] = (s->info.textures & (1u << i)) && r->tex[st][i] ? view_of(r, r->tex[st][i]) : NULL;
		if (s->info.textures & (1u << i)) {
			nv = i + 1;
		}
	}
	if (nv) {
		r->ctx->set_sampler_views(r->ctx, ps, 0, nv, 0, views);
	}
	void *smps[24] = {0};
	unsigned ns = 0;
	for (unsigned i = 0; i < 16; i++) {
		if (s->info.samplers & (1u << i)) {
			struct smtl_smp *x = r->smp[st][i];
			if (x) {
				if (x->cso == NULL) {
					x->cso = r->ctx->create_sampler_state(r->ctx, &x->st);
				}
				smps[i] = x->cso;
			}
			ns = i + 1;
		}
	}
	for (unsigned i = 0; i < s->info.nconst_samplers; i++) {
		struct smtl_smp *x = s->csamp[i];
		if (x && x->cso == NULL) {
			x->cso = r->ctx->create_sampler_state(r->ctx, &x->st);
		}
		smps[SWEETMTL_CONST_SAMPLER_BASE + i] = x ? x->cso : NULL;
		ns = SWEETMTL_CONST_SAMPLER_BASE + i + 1;
	}
	if (ns) {
		r->ctx->bind_sampler_states(r->ctx, ps, 0, ns, smps);
	}
}

static bool
draw_state(struct replay *r)
{
	struct smtl_pso *p = r->pso;
	if (p == NULL) {
		return false;
	}
	void *vs = stage_cso(r, &p->vs, MESA_SHADER_VERTEX), *fs = stage_cso(r, &p->fs, MESA_SHADER_FRAGMENT);
	if (vs == NULL) {
		return false;
	}
	if (vs != r->bound_vs) {
		r->ctx->bind_vs_state(r->ctx, vs);
		r->bound_vs = vs;
	}
	if (fs != r->bound_fs) {
		r->ctx->bind_fs_state(r->ctx, fs);
		r->bound_fs = fs;
	}
	if (p->blend_cso == NULL) {
		p->blend_cso = r->ctx->create_blend_state(r->ctx, &p->blend);
	}
	if (p->blend_cso != r->bound_blend) {
		r->ctx->bind_blend_state(r->ctx, p->blend_cso);
		r->bound_blend = p->blend_cso;
	}
	if (p->ve_cso == NULL) {
		p->ve_cso = r->ctx->create_vertex_elements_state(r->ctx, p->nve, p->ve);
	}
	if (p->ve_cso != r->bound_ve) {
		r->ctx->bind_vertex_elements_state(r->ctx, p->ve_cso);
		r->bound_ve = p->ve_cso;
	}
	struct pipe_vertex_buffer vbs[32];
	memset(vbs, 0, sizeof(vbs));
	for (unsigned k = 0; k < p->nvb; k++) {
		unsigned b = p->vb_buffer[k];
		if (r->buf[0][b].r) {
			vbs[k].buffer.resource = r->buf[0][b].r->res;
			vbs[k].buffer_offset = (unsigned)r->buf[0][b].off;
		}
	}
	r->ctx->set_vertex_buffers(r->ctx, p->nvb, vbs);
	/* depth/stencil */
	void *dsa;
	if (r->dsa) {
		if (r->dsa->cso == NULL) {
			r->dsa->cso = r->ctx->create_depth_stencil_alpha_state(r->ctx, &r->dsa->st);
		}
		dsa = r->dsa->cso;
	} else {
		if (r->dsa_default == NULL) {
			struct pipe_depth_stencil_alpha_state st = {0};
			r->dsa_default = r->ctx->create_depth_stencil_alpha_state(r->ctx, &st);
		}
		dsa = r->dsa_default;
	}
	if (dsa != r->bound_dsa) {
		r->ctx->bind_depth_stencil_alpha_state(r->ctx, dsa);
		r->bound_dsa = dsa;
	}
	/* diagnostics: culling off / the other winding as front (files, read once) */
	static int nocull = -1, flipwinding = -1;
	if (nocull < 0) {
		nocull = access(SWEETMTL_NOCULL_FILE, F_OK) == 0;
		flipwinding = access(SWEETMTL_FLIPWINDING_FILE, F_OK) == 0;
		if (nocull || flipwinding) {
			smtl_log("diagnostics: culling %s, front winding %s (%s, %s)", nocull ? "OFF" : "as asked",
				 flipwinding ? "FLIPPED" : "as mapped", SWEETMTL_NOCULL_FILE, SWEETMTL_FLIPWINDING_FILE);
		}
	}
	unsigned cull_was = r->rs.cull_face, ccw_was = r->rs.front_ccw;
	if (nocull) {
		r->rs.cull_face = PIPE_FACE_NONE;
	}
	if (flipwinding) {
		r->rs.front_ccw = !r->rs.front_ccw;
	}
	void *rs = rs_cso(r);
	r->rs.cull_face = cull_was;
	r->rs.front_ccw = ccw_was;
	if (rs != r->bound_rs) {
		r->ctx->bind_rasterizer_state(r->ctx, rs);
		r->bound_rs = rs;
	}
	r->ctx->set_viewport_states(r->ctx, 0, 1, &r->vp);
	r->ctx->set_scissor_states(r->ctx, 0, 1, &r->sc);
	r->ctx->set_stencil_ref(r->ctx, r->sref);
	r->ctx->set_blend_color(r->ctx, &r->bc);
	r->ctx->set_sample_mask(r->ctx, ~0u);
	bind_stage(r, 0, &p->vs);
	if (fs) {
		bind_stage(r, 1, &p->fs);
	}
	return true;
}

/* the CSOs bound to the context: unknown after copies and mipmaps (panfrost's blitter binds its own) */
static void
forget_bound(struct replay *r)
{
	r->bound_vs = r->bound_fs = r->bound_blend = r->bound_ve = r->bound_dsa = r->bound_rs = NULL;
}


/* ------------------------------------------------------------------------------------------------ frame dump */
/*
 * With SWEETMTL_DUMP_FILE present, one command list of 20 or more draws is logged: each pass, the first 8
 * draws and the first draw of every pipeline (state, buffer contents, indices), and the color, depth and
 * stencil at three points (center, upper left, lower right quarter) after each of the first pass's first 3
 * draws and at the end of the first 6 passes (read back after a flush, so that frame is slower).
 */
static unsigned dump_no;	/* dumps so far in this process */

/* a dump when the file is there and was touched since the last one (checked every 30th list of 20+ draws) */
static bool
dump_wanted(const struct smtl_cmds *c)
{
	static unsigned lists;
	static struct timespec last;
	struct stat st;
	if (c->draws < 20 || lists++ % 30 != 0 || dump_no >= 8 || stat(SWEETMTL_DUMP_FILE, &st) != 0) {
		return false;
	}
	if (st.st_mtimespec.tv_sec == last.tv_sec && st.st_mtimespec.tv_nsec == last.tv_nsec) {
		return false;
	}
	last = st.st_mtimespec;
	dump_no++;
	return true;
}

/*
 * The color target as a picture: every other pixel of every other row (375x667 for a drawable), raw 4 bytes
 * a pixel as stored (BGRA), in /private/var/tmp/sweetmtl-dump-N-K.raw (Maps may write there).
 */
static void
dump_snapshot(struct replay *r, const char *when)
{
	static unsigned k;
	const struct pipe_surface *sf = &r->fb.cbufs[0];
	if (r->fb.nr_cbufs == 0 || sf->texture == NULL || util_format_get_blocksize(sf->format) != 4 || k >= 40) {
		return;
	}
	struct pipe_fence_handle *f = NULL;
	r->ctx->flush(r->ctx, &f, 0);
	if (f) {
		r->d->screen->fence_finish(r->d->screen, NULL, f, 5000000000ull);
		r->d->screen->fence_reference(r->d->screen, &f, NULL);
	}
	unsigned w = r->fbw, h = r->fbh, ow = (w + 1) / 2, oh = (h + 1) / 2;
	struct pipe_box box;
	u_box_3d(0, 0, (int)sf->first_layer, (int)w, (int)h, 1, &box);
	struct pipe_transfer *t = NULL;
	const uint8_t *p = r->ctx->texture_map(r->ctx, sf->texture, sf->level, PIPE_MAP_READ, &box, &t);
	if (p == NULL) {
		smtl_log("dump snapshot %s: texture_map failed", when);
		return;
	}
	uint32_t *out = malloc((size_t)ow * oh * 4);
	for (unsigned y = 0; out && y < oh; y++) {
		const uint32_t *row = (const uint32_t *)(p + (size_t)(2 * y) * t->stride);
		for (unsigned x = 0; x < ow; x++) {
			out[(size_t)y * ow + x] = row[2 * x];
		}
	}
	r->ctx->texture_unmap(r->ctx, t);
	char path[96];
	snprintf(path, sizeof(path), "/private/var/tmp/sweetmtl-dump-%u-%02u.raw", dump_no, k);
	int fd = out ? open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644) : -1;
	bool ok = fd >= 0 && write(fd, out, (size_t)ow * oh * 4) == (ssize_t)((size_t)ow * oh * 4);
	if (fd >= 0) {
		close(fd);
	}
	free(out);
	smtl_log("dump snapshot %u %s: %s %ux%u %s%s", k, when, path, ow, oh, util_format_short_name(sf->format), ok ? "" : " WRITE FAILED");
	k++;
}

/* a texture's format, size and its first texels (as stored) */
static void
dump_tex(struct replay *r, const char *what, unsigned idx, struct smtl_res *t)
{
	if (t == NULL || t->res == NULL) {
		smtl_log("dump   %s t%u: none", what, idx);
		return;
	}
	struct pipe_resource *res = t->res;
	unsigned bs = util_format_get_blocksize(res->format);
	uint8_t v[4][16] = {{0}};
	unsigned xs[4] = {0, 1, res->width0 / 2, res->width0 - 1}, n = 0;
	for (unsigned i = 0; i < 4 && bs <= 16 && res->target != PIPE_BUFFER; i++) {
		struct pipe_box box;
		u_box_3d((int)xs[i], 0, 0, 1, 1, 1, &box);
		struct pipe_transfer *x = NULL;
		void *p = r->ctx->texture_map(r->ctx, res, 0, PIPE_MAP_READ, &box, &x);
		if (p) {
			memcpy(v[i], p, bs);
			r->ctx->texture_unmap(r->ctx, x);
			n++;
		}
	}
	char line[200];
	int k = snprintf(line, sizeof(line), "dump   %s t%u: %s %ux%u levels %u view %s:", what, idx, util_format_short_name(res->format),
			 res->width0, res->height0, res->last_level + 1u, util_format_short_name(t->format));
	for (unsigned i = 0; i < n && k < (int)sizeof(line) - 40; i++) {
		k += snprintf(line + k, sizeof(line) - (size_t)k, " x%u=", xs[i]);
		for (unsigned b = 0; b < bs && b < 16 && k < (int)sizeof(line) - 4; b++) {
			k += snprintf(line + k, sizeof(line) - (size_t)k, "%02x", v[i][b]);
		}
	}
	smtl_log("%s", line);
}

static void
dump_buf(const char *what, unsigned idx, const struct smtl_res *b, size_t off)
{
	if (b == NULL) {
		smtl_log("dump   %s b%u: none", what, idx);
		return;
	}
	if (b->cpu == NULL || off >= b->size) {
		smtl_log("dump   %s b%u: %zu+%zu, no CPU view", what, idx, b->size, off);
		return;
	}
	const uint8_t *q = (const uint8_t *)b->cpu + off;
	size_t n = MIN2((b->size - off) / 4, 8);
	char line[200];
	int k = snprintf(line, sizeof(line), "dump   %s b%u: %zu+%zu:", what, idx, b->size, off);
	for (size_t i = 0; i < n && k < (int)sizeof(line) - 16; i++) {
		float f;
		memcpy(&f, q + 4 * i, 4);
		k += snprintf(line + k, sizeof(line) - (size_t)k, " %.4g", f);
	}
	uint32_t w[2] = {0};
	memcpy(w, q, MIN2(n, 2) * 4);
	if (k < (int)sizeof(line) - 24) {
		snprintf(line + k, sizeof(line) - (size_t)k, " [%08x %08x]", w[0], w[1]);
	}
	smtl_log("%s", line);
}

static void
dump_draw(struct replay *r, const struct c_draw *x, bool indexed)
{
	struct smtl_pso *p = r->pso;
	smtl_log("dump draw %u (pass %u #%u): %s prim %u count %u start %u instances %u base %u", r->dump_draw, r->dump_pass,
		 r->dump_pass_draw, p->name, x->prim, x->count, x->start, x->instances, x->base_instance);
	if (indexed && x->ib) {
		unsigned v[6] = {0};
		const uint8_t *q = x->ib->cpu ? (const uint8_t *)x->ib->cpu + x->offset : NULL;
		for (unsigned i = 0; q && i < 6 && i < x->count && x->offset + (i + 1) * x->index_size <= x->ib->size; i++) {
			uint16_t h16;
			if (x->index_size == 2) {
				memcpy(&h16, q + 2 * i, 2);
				v[i] = h16;
			} else {
				memcpy(&v[i], q + 4 * i, 4);
			}
		}
		smtl_log("dump   indices %u-bit at %zu of %zu, base vertex %d: %u %u %u %u %u %u", x->index_size * 8, x->offset, x->ib->size,
			 x->base_vertex, v[0], v[1], v[2], v[3], v[4], v[5]);
	}
	const struct pipe_depth_stencil_alpha_state *z = r->dsa ? &r->dsa->st : NULL;
	float vw = r->vp.scale[0] * 2, vh = -r->vp.scale[1] * 2;
	smtl_log("dump   depth %u func %u write %u | stencil %u func %u ops %u/%u/%u masks %02x/%02x ref %u | vp %.1f,%.1f %.1fx%.1f z %.3f..%.3f",
		 z ? z->depth_enabled : 0, z ? z->depth_func : 0, z ? z->depth_writemask : 0, z ? z->stencil[0].enabled : 0,
		 z ? z->stencil[0].func : 0, z ? z->stencil[0].fail_op : 0, z ? z->stencil[0].zfail_op : 0, z ? z->stencil[0].zpass_op : 0,
		 z ? z->stencil[0].valuemask : 0, z ? z->stencil[0].writemask : 0, r->sref.ref_value[0], r->vp.translate[0] - vw / 2,
		 r->vp.translate[1] - vh / 2, vw, vh, r->vp.translate[2], r->vp.translate[2] + r->vp.scale[2]);
	smtl_log("dump   scissor %u,%u..%u,%u cull %u ccw %u fill %u clamp %u | blend %u mask %x | vs buffers %x fs buffers %x textures %x/%x",
		 r->sc.minx, r->sc.miny, r->sc.maxx, r->sc.maxy, r->rs.cull_face, r->rs.front_ccw, r->rs.fill_front, r->rs.depth_clamp,
		 p->blend.rt[0].blend_enable, p->blend.rt[0].colormask, p->vs.info.buffers, p->fs.info.buffers, p->vs.info.textures,
		 p->fs.info.textures);
	uint32_t vm = p->vs.info.buffers;
	for (unsigned k = 0; k < p->nvb; k++) {
		vm |= 1u << p->vb_buffer[k];
	}
	for (unsigned i = 0; i < 31; i++) {
		if (vm & (1u << i)) {
			dump_buf("vs", i, r->buf[0][i].r, r->buf[0][i].off);
		}
	}
	for (unsigned i = 0; i < 31; i++) {
		if (p->fs.info.buffers & (1u << i)) {
			dump_buf("fs", i, r->buf[1][i].r, r->buf[1][i].off);
		}
	}
	for (unsigned i = 0; i < 32; i++) {
		if (p->fs.info.textures & (1u << i)) {
			dump_tex(r, "fs", i, r->tex[1][i]);
		}
		if (p->vs.info.textures & (1u << i)) {
			dump_tex(r, "vs", i, r->tex[0][i]);
		}
	}
	for (unsigned i = 0; i < 16; i++) {
		struct smtl_smp *x = (p->fs.info.samplers & (1u << i)) ? r->smp[1][i] : NULL;
		if (x) {
			smtl_log("dump   fs s%u: min %u mag %u mip %u wrap %u/%u compare %u", i, x->st.min_img_filter, x->st.mag_img_filter,
				 x->st.min_mip_filter, x->st.wrap_s, x->st.wrap_t, x->st.compare_mode);
		}
	}
	for (unsigned i = 0; i < p->fs.info.nconst_samplers; i++) {
		struct smtl_smp *x = p->fs.csamp[i];
		if (x) {
			smtl_log("dump   fs constexpr s%u: min %u mag %u mip %u wrap %u/%u compare %u", i, x->st.min_img_filter,
				 x->st.mag_img_filter, x->st.min_mip_filter, x->st.wrap_s, x->st.wrap_t, x->st.compare_mode);
		}
	}
}

static bool
read_texel(struct replay *r, const struct pipe_surface *sf, unsigned x, unsigned y, void *out, size_t n)
{
	if (sf->texture == NULL) {
		return false;
	}
	struct pipe_box box;
	u_box_3d((int)x, (int)y, (int)sf->first_layer, 1, 1, 1, &box);
	struct pipe_transfer *t = NULL;
	void *p = r->ctx->texture_map(r->ctx, sf->texture, sf->level, PIPE_MAP_READ, &box, &t);
	if (p == NULL) {
		return false;
	}
	memcpy(out, p, n);
	r->ctx->texture_unmap(r->ctx, t);
	return true;
}

static void
dump_read(struct replay *r, const char *when)
{
	struct pipe_fence_handle *f = NULL;
	r->ctx->flush(r->ctx, &f, 0);
	if (f) {
		r->d->screen->fence_finish(r->d->screen, NULL, f, 5000000000ull);
		r->d->screen->fence_reference(r->d->screen, &f, NULL);
	}
	unsigned xs[3] = {r->fbw / 2, r->fbw / 4, r->fbw * 3 / 4}, ys[3] = {r->fbh / 2, r->fbh / 4, r->fbh * 3 / 4};
	uint32_t c[3] = {0}, st[3] = {0};
	float z[3] = {0};
	bool hc = false, hz = false;
	for (int k = 0; k < 3; k++) {
		hc = (r->fb.nr_cbufs > 0 && read_texel(r, &r->fb.cbufs[0], xs[k], ys[k], &c[k], 4)) || hc;
		uint8_t t[8] = {0};
		size_t zn = r->fb.zsbuf.texture ? util_format_get_blocksize(r->fb.zsbuf.format) : 0;
		if (zn && zn <= 8 && read_texel(r, &r->fb.zsbuf, xs[k], ys[k], t, zn)) {
			hz = true;
			memcpy(&z[k], t, 4);
			st[k] = zn == 8 ? t[4] : t[3];
		}
	}
	smtl_log("dump read %s: color %08x %08x %08x%s | depth %.4f %.4f %.4f stencil %u %u %u%s", when, c[0], c[1], c[2],
		 hc ? "" : " (none)", z[0], z[1], z[2], st[0], st[1], st[2], hz ? "" : " (none)");
}

static void
replay(struct replay *r, struct smtl_cmds *c)
{
	struct pipe_context *ctx = r->ctx;
	static unsigned logged_bad;
	forget_bound(r);
	r->dumping = dump_wanted(c);
	r->dump_draw = r->dump_pass = r->dump_pass_draw = 0;
	if (r->dumping) {
		smtl_log("dump: command list of %u draws in %u passes", c->draws, c->passes);
	}
	for (size_t off = 0; off < c->len;) {
		struct cmd *h = (struct cmd *)(c->data + off);
		off += h->size;
		switch (h->type) {
		case C_RENDER_BEGIN:
			pass_begin(r, &((struct c_pass *)h)->p);
			if (r->dumping) {
				const struct smtl_pass *pp = &((struct c_pass *)h)->p;
				smtl_log("dump pass %u: %ux%u color0 %s load %u store %u, depth %s load %u (clear %.3f), stencil load %u (clear %u)",
					 r->dump_pass, r->fbw, r->fbh,
					 r->fb.nr_cbufs ? util_format_short_name(r->fb.cbufs[0].format) : "none", pp->color[0].load,
					 pp->color[0].store, r->fb.zsbuf.texture ? util_format_short_name(r->fb.zsbuf.format) : "none",
					 pp->depth.load, (double)pp->clear_depth, pp->stencil.load, (unsigned)pp->clear_stencil);
				r->dump_pass_draw = 0;
			}
			break;
		case C_RENDER_END:
			if (r->dumping) {
				if (r->dump_pass < 6) {
					char w[32];
					snprintf(w, sizeof(w), "end of pass %u", r->dump_pass);
					dump_read(r, w);
					dump_snapshot(r, w);
				}
				r->dump_pass++;
			}
			pass_end(r);
			break;
		case C_PSO:
			r->pso = ((struct c_ptr *)h)->p;
			break;
		case C_DSA:
			r->dsa = ((struct c_ptr *)h)->p;
			break;
		case C_BUFFER: {
			struct c_bind *x = (struct c_bind *)h;
			if (x->stage < 3 && x->index < 31) {
				r->buf[x->stage][x->index].r = x->r;
				r->buf[x->stage][x->index].off = x->offset;
			}
			break;
		}
		case C_BUFFER_OFFSET: {
			struct c_bind *x = (struct c_bind *)h;
			if (x->stage < 3 && x->index < 31) {
				r->buf[x->stage][x->index].off = x->offset;
			}
			break;
		}
		case C_TEXTURE: {
			struct c_bind *x = (struct c_bind *)h;
			if (x->stage < 3 && x->index < 32) {
				r->tex[x->stage][x->index] = x->r;
			}
			break;
		}
		case C_SAMPLER: {
			struct c_bind *x = (struct c_bind *)h;
			if (x->stage < 3 && x->index < 16) {
				r->smp[x->stage][x->index] = x->obj;
			}
			break;
		}
		case C_VIEWPORT: {
			struct c_vals *v = (struct c_vals *)h;
			r->vp.scale[0] = (float)(v->v[2] / 2);
			r->vp.scale[1] = (float)(-v->v[3] / 2);
			r->vp.scale[2] = (float)(v->v[5] - v->v[4]);
			r->vp.translate[0] = (float)(v->v[0] + v->v[2] / 2);
			r->vp.translate[1] = (float)(v->v[1] + v->v[3] / 2);
			r->vp.translate[2] = (float)v->v[4];
			break;
		}
		case C_SCISSOR: {
			struct c_vals *v = (struct c_vals *)h;
			r->sc.minx = (uint16_t)MIN2(v->u[0], r->fbw);
			r->sc.miny = (uint16_t)MIN2(v->u[1], r->fbh);
			r->sc.maxx = (uint16_t)MIN2(v->u[0] + v->u[2], r->fbw);
			r->sc.maxy = (uint16_t)MIN2(v->u[1] + v->u[3], r->fbh);
			break;
		}
		case C_CULL:
			r->rs.cull_face = ((struct c_vals *)h)->u[0] == 1 ? PIPE_FACE_FRONT : ((struct c_vals *)h)->u[0] == 2 ? PIPE_FACE_BACK : PIPE_FACE_NONE;
			break;
		case C_WINDING:
			/*
			 * MTLWindingCounterClockwise 1 -> front_ccw: gallium's winding as Metal's, the viewport's y flip
			 * included. Measured: the opposite (front_ccw for Clockwise) culled every road, building and
			 * park in Maps (cull back + CounterClockwise; Maps in Explore 2026-12-13, sweetlog-g10: right
			 * with the winding flipped, right with culling off, missing as mapped before).
			 */
			r->rs.front_ccw = ((struct c_vals *)h)->u[0] != 0;
			break;
		case C_FILL:
			r->rs.fill_front = r->rs.fill_back = ((struct c_vals *)h)->u[0] == 1 ? PIPE_POLYGON_MODE_LINE : PIPE_POLYGON_MODE_FILL;
			break;
		case C_DEPTH_BIAS: {
			struct c_vals *v = (struct c_vals *)h;
			r->rs.offset_units = (float)v->v[0];
			r->rs.offset_scale = (float)v->v[1];
			r->rs.offset_clamp = (float)v->v[2];
			r->rs.offset_tri = v->v[0] != 0 || v->v[1] != 0;
			break;
		}
		case C_DEPTH_CLIP:
			r->rs.depth_clip_near = r->rs.depth_clip_far = ((struct c_vals *)h)->u[0] == 0;
			r->rs.depth_clamp = ((struct c_vals *)h)->u[0] != 0;
			break;
		case C_BLEND_COLOR: {
			struct c_vals *v = (struct c_vals *)h;
			for (int k = 0; k < 4; k++) {
				r->bc.color[k] = (float)v->v[k];
			}
			break;
		}
		case C_STENCIL_REF: {
			struct c_vals *v = (struct c_vals *)h;
			r->sref.ref_value[0] = (uint8_t)v->u[0];
			r->sref.ref_value[1] = (uint8_t)v->u[1];
			break;
		}
		case C_DRAW:
		case C_DRAW_INDEXED: {
			struct c_draw *x = (struct c_draw *)h;
			if (!r->in_pass || !draw_state(r)) {
				if (logged_bad++ < 5) {
					smtl_log("draw skipped (%s)", r->in_pass ? "no pipeline" : "outside a render pass");
				}
				break;
			}
			struct pipe_draw_info info = {
				.mode = prim(x->prim),
				.instance_count = MAX2(x->instances, 1),
				.start_instance = x->base_instance,
			};
			struct pipe_draw_start_count_bias dr = {.start = x->start, .count = x->count};
			if (h->type == C_DRAW_INDEXED) {
				info.index_size = (uint16_t)x->index_size;
				info.index.resource = x->ib->res;
				dr.start = (unsigned)(x->offset / x->index_size);
				dr.index_bias = x->base_vertex;
			}
			bool first_of_pso = r->dumping && r->pso->dumped != dump_no;
			bool dump_this = r->dumping && (r->dump_draw < 8 || first_of_pso);
			if (dump_this) {
				dump_draw(r, x, h->type == C_DRAW_INDEXED);
				r->pso->dumped = dump_no;
			}
			ctx->draw_vbo(ctx, &info, 0, NULL, &dr, 1);
			if (r->dumping) {
				if (r->dump_pass == 0 && r->dump_pass_draw < 3) {
					char w[32];
					snprintf(w, sizeof(w), "after draw %u", r->dump_draw);
					dump_read(r, w);
				}
				if (first_of_pso || r->dump_draw == 0) {
					char w[96];
					snprintf(w, sizeof(w), "after draw %u (%s)", r->dump_draw, r->pso->name);
					dump_snapshot(r, w);
				}
				r->dump_draw++;
				r->dump_pass_draw++;
			}
			break;
		}
		case C_COPY_BUFFER: {
			forget_bound(r);
			struct c_copy *x = (struct c_copy *)h;
			struct pipe_box box;
			u_box_1d((int)x->soff, (int)x->size, &box);
			ctx->resource_copy_region(ctx, x->dst->res, 0, (unsigned)x->doff, 0, 0, x->src->res, 0, &box);
			break;
		}
		case C_COPY_BUFFER_TEXTURE: {
			forget_bound(r);
			struct c_copy *x = (struct c_copy *)h;
			struct pipe_box box;
			unsigned layer = x->dst->res->target == PIPE_TEXTURE_3D ? x->dz : x->dslice;
			u_box_3d((int)x->dx, (int)x->dy, (int)layer, (int)x->w, (int)x->h_, (int)MAX2(x->d, 1), &box);
			ctx->texture_subdata(ctx, x->dst->res, x->dlevel, PIPE_MAP_WRITE, &box, (uint8_t *)x->src->cpu + x->soff,
					     (unsigned)x->bpr, (unsigned)(x->bpi ? x->bpi : x->bpr * x->h_));
			break;
		}
		case C_COPY_TEXTURE: {
			forget_bound(r);
			struct c_copy *x = (struct c_copy *)h;
			struct pipe_box box;
			unsigned sl = x->src->res->target == PIPE_TEXTURE_3D ? x->sz : x->sslice;
			unsigned dl = x->dst->res->target == PIPE_TEXTURE_3D ? x->dz : x->dslice;
			u_box_3d((int)x->sx, (int)x->sy, (int)sl, (int)x->w, (int)x->h_, (int)MAX2(x->d, 1), &box);
			ctx->resource_copy_region(ctx, x->dst->res, x->dlevel, x->dx, x->dy, dl, x->src->res, x->slevel, &box);
			break;
		}
		case C_FILL_BUFFER: {
			forget_bound(r);
			struct c_copy *x = (struct c_copy *)h;
			ctx->clear_buffer(ctx, x->dst->res, (unsigned)x->doff, (unsigned)x->size, &x->value, 1);
			break;
		}
		case C_MIPMAPS: {
			forget_bound(r);
			struct c_copy *x = (struct c_copy *)h;
			util_gen_mipmap(ctx, x->dst->res, x->dst->res->format, 0, x->dst->res->last_level, 0,
					util_max_layer(x->dst->res, 0), PIPE_TEX_FILTER_LINEAR);
			break;
		}
		default:
			break;
		}
	}
	if (r->in_pass) {
		pass_end(r);
	}
	/* drawables rendered aside: copied into their surface after completion (done thread) */
	ctx->flush(ctx, &c->fence, 0);
}

static void *
queue_thread(void *arg)
{
	struct smtl_dev *d = arg;
	pthread_setname_np("sweetmtl.queue");
	memset(&R, 0, sizeof(R));
	R.d = d;
	R.ctx = d->ctx;
	for (;;) {
		pthread_mutex_lock(&d->qlock);
		while (d->qhead == NULL) {
			pthread_cond_wait(&d->qcond, &d->qlock);
		}
		struct smtl_cmds *c = d->qhead;
		d->qhead = c->next;
		if (d->qhead == NULL) {
			d->qtail = NULL;
		}
		c->next = NULL;
		pthread_mutex_unlock(&d->qlock);
		pthread_mutex_lock(&d->aux_lock);
		garbage(&R);
		replay(&R, c);
		pthread_mutex_unlock(&d->aux_lock);
		/* the bindings refer to this list's resources: forget them */
		memset(R.buf, 0, sizeof(R.buf));
		memset(R.tex, 0, sizeof(R.tex));
		R.pso = NULL;
		R.dsa = NULL;
		pthread_mutex_lock(&d->qlock);
		if (d->dtail) {
			d->dtail->next = c;
		} else {
			d->dhead = c;
		}
		d->dtail = c;
		pthread_cond_broadcast(&d->dcond);
		pthread_mutex_unlock(&d->qlock);
	}
	return NULL;
}

static void
copy_to_surface(struct smtl_dev *d, struct smtl_res *t)
{
	IOSurfaceRef s = t->surface;
	IOSurfaceLock(s, 0, NULL);
	uint8_t *dst = IOSurfaceGetBaseAddress(s);
	size_t pitch = IOSurfaceGetBytesPerRow(s);
	unsigned w = MIN2(t->res->width0, (unsigned)IOSurfaceGetWidth(s)), h = MIN2(t->res->height0, (unsigned)IOSurfaceGetHeight(s));
	smtl_texture_read(d, t, 0, 0, 0, 0, w, h, dst, pitch);
	IOSurfaceUnlock(s, 0, NULL);
}

static void *
done_thread(void *arg)
{
	struct smtl_dev *d = arg;
	pthread_setname_np("sweetmtl.done");
	for (;;) {
		pthread_mutex_lock(&d->qlock);
		while (d->dhead == NULL) {
			pthread_cond_wait(&d->dcond, &d->qlock);
		}
		struct smtl_cmds *c = d->dhead;
		d->dhead = c->next;
		if (d->dhead == NULL) {
			d->dtail = NULL;
		}
		pthread_mutex_unlock(&d->qlock);
		int status = 0;
		if (c->fence) {
			if (!d->screen->fence_finish(d->screen, NULL, c->fence, 5000000000ull)) {
				smtl_log("command list did not finish in 5 s (%u passes, %u draws)", c->passes, c->draws);
				status = -ETIMEDOUT;
			}
			d->screen->fence_reference(d->screen, &c->fence, NULL);
		}
		for (unsigned i = 0; i < c->nsurfaces; i++) {
			struct smtl_res *t = c->surfaces[i];
			if (t->shadow) {
				copy_to_surface(d, t);
			} else {
				sweet_panthor_surface_written(t->surface_id);
			}
		}
		if (c->scheduled) {
			c->scheduled(c->user);
		}
		if (c->done) {
			c->done(c->user, status);
		}
		smtl_cmds_free(c);
	}
	return NULL;
}
