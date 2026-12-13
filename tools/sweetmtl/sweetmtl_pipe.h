/*
 * SweetMetal's GPU side: Mesa gallium panfrost (the Mali-G610 through sweet_panthor and the kernel's SweetMali).
 * Plain C with opaque handles, so the Objective-C classes never see Mesa's headers.
 *
 * Threads: resources, samplers and pipelines are made on any thread (the gallium objects that belong to a
 * context are made later, on the device's queue thread). Command lists are recorded on any thread and
 * replayed in commit order by the queue thread into one pipe_context; a second context (under a lock) does
 * texture uploads and reads for the app's threads.
 */
#ifndef SWEETMTL_PIPE_H
#define SWEETMTL_PIPE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sweetmtl_air.h"

#ifdef __cplusplus
extern "C" {
#endif

struct smtl_dev;
struct smtl_res;
struct smtl_pso;
struct smtl_smp;
struct smtl_dsa;
struct smtl_cmds;

/* the device (one per process), or NULL with a message */
struct smtl_dev *smtl_dev_create(char *err, size_t errsize);
const char *smtl_dev_name(struct smtl_dev *d);
void smtl_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* ------------------------------------------------------------------------------- resources (refcounted) */
struct smtl_res *smtl_buffer_new(struct smtl_dev *d, size_t size);
void *smtl_res_cpu(struct smtl_res *r);
uint64_t smtl_res_gpu(struct smtl_res *r);
size_t smtl_res_size(struct smtl_res *r);

struct smtl_tex_desc {
	unsigned type;		/* MTLTextureType */
	unsigned format;	/* MTLPixelFormat */
	unsigned width, height, depth, levels, array, samples;
	unsigned usage;		/* MTLTextureUsage */
	unsigned memoryless;	/* MTLStorageModeMemoryless: one shared resource per shape */
};
/* NULL when the format has no Mali equivalent (logged) */
struct smtl_res *smtl_texture_new(struct smtl_dev *d, const struct smtl_tex_desc *desc);
/* a texture over an IOSurface's memory (drawables); NULL if the surface cannot be rendered into in place */
struct smtl_res *smtl_texture_iosurface(struct smtl_dev *d, const struct smtl_tex_desc *desc, void *iosurface, unsigned plane);
/* a view: the same memory, another format (for sampling) */
struct smtl_res *smtl_texture_view(struct smtl_res *parent, unsigned format, unsigned swizzle);
void smtl_res_ref(struct smtl_res *r);
void smtl_res_unref(struct smtl_res *r);
bool smtl_format_supported(unsigned mtl_format);
/* app-thread copies (Metal's replaceRegion / getBytes); level, slice, box in texels */
void smtl_texture_write(struct smtl_dev *d, struct smtl_res *t, unsigned level, unsigned slice, unsigned x, unsigned y,
			unsigned z, unsigned w, unsigned h, unsigned depth, const void *data, size_t bpr, size_t bpi);
void smtl_texture_read(struct smtl_dev *d, struct smtl_res *t, unsigned level, unsigned slice, unsigned x, unsigned y,
		       unsigned w, unsigned h, void *data, size_t bpr);

/* ------------------------------------------------------------------------------- states */
struct smtl_sampler_desc {
	unsigned min, mag, mip;		/* MTLSamplerMinMagFilter / MTLSamplerMipFilter */
	unsigned s, t, r;		/* MTLSamplerAddressMode */
	unsigned aniso, compare;	/* compare: MTLCompareFunction, 7 (always) / 0 never... -1 none */
	int has_compare;
	float lod_min, lod_max;
	unsigned border;		/* MTLSamplerBorderColor */
	bool normalized;
};
struct smtl_smp *smtl_sampler_new(struct smtl_dev *d, const struct smtl_sampler_desc *desc);
/* AIR's packed constexpr sampler state */
struct smtl_smp *smtl_sampler_from_air(struct smtl_dev *d, uint64_t packed);
void smtl_sampler_free(struct smtl_smp *s);

struct smtl_stencil_desc {
	unsigned func, fail, zfail, pass, read_mask, write_mask;
};
struct smtl_dsa_desc {
	unsigned depth_func;		/* MTLCompareFunction */
	bool depth_write;
	bool stencil;			/* front and back given */
	struct smtl_stencil_desc front, back;
};
struct smtl_dsa *smtl_dsa_new(struct smtl_dev *d, const struct smtl_dsa_desc *desc);
void smtl_dsa_free(struct smtl_dsa *s);

/* ------------------------------------------------------------------------------- pipelines */
struct smtl_function {
	const void *bitcode;
	size_t size;
	const char *name;
	sweetmtl_fc_lookup fc;
	void *fc_user;
};

struct smtl_blend_desc {
	bool enable;
	unsigned rgb_op, alpha_op;		/* MTLBlendOperation */
	unsigned rgb_src, rgb_dst, alpha_src, alpha_dst;	/* MTLBlendFactor */
	unsigned write_mask;			/* MTLColorWriteMask */
};

struct smtl_pso_desc {
	struct smtl_function vertex, fragment;
	unsigned color_format[8];		/* MTLPixelFormat */
	struct smtl_blend_desc blend[8];
	unsigned depth_format, stencil_format;
	bool alpha_to_coverage;
	unsigned sample_count;
	struct {
		unsigned format, offset, buffer;	/* MTLVertexFormat */
	} attr[31];
	struct {
		unsigned stride, step_function, step_rate;
	} layout[31];
	const char *label;
};
/*
 * sweetmtl-test's check of one function: translated, and with compile also compiled for the Mali (a CSO made
 * and deleted on the upload context). 0 and a summary, or -1 and the error, in msg. With nir_dir the NIR is
 * written to nir_dir/<name>.nir.
 */
int smtl_translate_test(struct smtl_dev *d, const struct smtl_function *f, bool compile, const char *nir_dir, char *msg,
			size_t msgsize);

/* translates and links both functions; NULL with a message on failure */
struct smtl_pso *smtl_pso_new(struct smtl_dev *d, const struct smtl_pso_desc *desc, char *err, size_t errsize);
void smtl_pso_free(struct smtl_pso *p);

/* ------------------------------------------------------------------------------- command lists */
struct smtl_attachment {
	struct smtl_res *tex, *resolve;
	unsigned level, slice, resolve_level, resolve_slice;
	unsigned load, store;			/* MTLLoadAction / MTLStoreAction */
	double clear[4];
};
struct smtl_pass {
	struct smtl_attachment color[8], depth, stencil;
	double clear_depth;
	unsigned clear_stencil;
};

struct smtl_cmds *smtl_cmds_new(struct smtl_dev *d);
void smtl_cmds_free(struct smtl_cmds *c);

void smtl_cmd_render_begin(struct smtl_cmds *c, const struct smtl_pass *pass);
void smtl_cmd_render_end(struct smtl_cmds *c);
void smtl_cmd_pso(struct smtl_cmds *c, struct smtl_pso *p);
void smtl_cmd_dsa(struct smtl_cmds *c, struct smtl_dsa *s);
/* stage: 0 vertex, 1 fragment, 2 compute */
void smtl_cmd_buffer(struct smtl_cmds *c, unsigned stage, unsigned index, struct smtl_res *r, size_t offset);
void smtl_cmd_buffer_offset(struct smtl_cmds *c, unsigned stage, unsigned index, size_t offset);
void smtl_cmd_bytes(struct smtl_cmds *c, unsigned stage, unsigned index, const void *data, size_t size);
void smtl_cmd_texture(struct smtl_cmds *c, unsigned stage, unsigned index, struct smtl_res *t);
void smtl_cmd_sampler(struct smtl_cmds *c, unsigned stage, unsigned index, struct smtl_smp *s);
void smtl_cmd_viewport(struct smtl_cmds *c, double x, double y, double w, double h, double znear, double zfar);
void smtl_cmd_scissor(struct smtl_cmds *c, unsigned x, unsigned y, unsigned w, unsigned h);
void smtl_cmd_cull(struct smtl_cmds *c, unsigned mode);
void smtl_cmd_winding(struct smtl_cmds *c, unsigned winding);
void smtl_cmd_fill(struct smtl_cmds *c, unsigned mode);
void smtl_cmd_depth_bias(struct smtl_cmds *c, float bias, float slope, float clamp);
void smtl_cmd_depth_clip(struct smtl_cmds *c, unsigned mode);
void smtl_cmd_blend_color(struct smtl_cmds *c, float r, float g, float b, float a);
void smtl_cmd_stencil_ref(struct smtl_cmds *c, unsigned front, unsigned back);
void smtl_cmd_draw(struct smtl_cmds *c, unsigned prim, unsigned start, unsigned count, unsigned instances, unsigned base_instance);
void smtl_cmd_draw_indexed(struct smtl_cmds *c, unsigned prim, unsigned count, unsigned index_size, struct smtl_res *ib,
			   size_t offset, unsigned instances, int base_vertex, unsigned base_instance);
void smtl_cmd_copy_buffer(struct smtl_cmds *c, struct smtl_res *src, size_t soff, struct smtl_res *dst, size_t doff, size_t size);
void smtl_cmd_copy_buffer_to_texture(struct smtl_cmds *c, struct smtl_res *src, size_t soff, size_t bpr, size_t bpi, unsigned w,
				     unsigned h, unsigned depth, struct smtl_res *dst, unsigned slice, unsigned level, unsigned x,
				     unsigned y, unsigned z);
void smtl_cmd_copy_texture(struct smtl_cmds *c, struct smtl_res *src, unsigned sslice, unsigned slevel, unsigned sx, unsigned sy,
			   unsigned sz, unsigned w, unsigned h, unsigned depth, struct smtl_res *dst, unsigned dslice,
			   unsigned dlevel, unsigned dx, unsigned dy, unsigned dz);
void smtl_cmd_fill_buffer(struct smtl_cmds *c, struct smtl_res *r, size_t offset, size_t size, uint8_t value);
void smtl_cmd_mipmaps(struct smtl_cmds *c, struct smtl_res *t);

/*
 * Hands the list to the queue thread (it owns it from then on). scheduled() runs once the GPU has finished
 * it (Metal's "scheduled" comes that late here, so drawables are presented complete), then done(); both on
 * the completion thread, status 0 or a negative error.
 */
void smtl_cmds_commit(struct smtl_cmds *c, void (*scheduled)(void *user), void (*done)(void *user, int status), void *user);

#ifdef __cplusplus
}
#endif

#endif
