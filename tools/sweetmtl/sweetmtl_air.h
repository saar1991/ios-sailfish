/*
 * SweetMetal: Metal shaders (AIR, the LLVM bitcode inside .metallib files) to NIR for gallium panfrost.
 *
 * One function of a library becomes one nir_shader. Function constants are substituted first (the caller
 * looks their values up), LLVM inlines and simplifies, then the IR is walked into NIR with unstructured
 * control flow (blocks and gotos, phis through variables) and nir_lower_goto_ifs makes it structured.
 *
 * Interface the driver fills in at draw time (constant buffer 0 of each stage, SWEETMTL_CB0_*):
 *   bytes 0..247   the GPU addresses of [[buffer(0..30)]] (64-bit each)
 *   bytes 248..255 the GPU address of the shader's own constant data (globals in constant memory)
 * Shader inputs: [[attribute(n)]] -> VERT_ATTRIB_GENERIC0 + n; varyings VARYING_SLOT_VAR0 + i in the order of
 * the vertex function's outputs (the fragment function finds them by name); [[color(n)]] -> FRAG_RESULT_DATA0 + n.
 * [[texture(n)]] -> texture n; [[sampler(n)]] -> sampler n; constexpr samplers -> samplers 16 + i.
 */
#ifndef SWEETMTL_AIR_H
#define SWEETMTL_AIR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct nir_shader;
struct nir_shader_compiler_options;

#define SWEETMTL_MAX_BUFFERS 31
#define SWEETMTL_CB0_CONSTDATA (SWEETMTL_MAX_BUFFERS * 8)
#define SWEETMTL_CB0_SIZE (SWEETMTL_CB0_CONSTDATA + 8)
#define SWEETMTL_MAX_VARYINGS 32
#define SWEETMTL_CONST_SAMPLER_BASE 16

/* a function constant's value: true if the app set it; value gets up to 16 bytes */
typedef bool (*sweetmtl_fc_lookup)(void *user, const char *name, unsigned index, const char *type, void *value,
				   unsigned size);

struct sweetmtl_varying {
	char name[96];
	unsigned slot;	   /* VARYING_SLOT_VAR0 + i */
	unsigned components;
	unsigned interp;   /* INTERP_MODE_* */
};

struct sweetmtl_shader_info {
	int stage;			/* MESA_SHADER_VERTEX / FRAGMENT / COMPUTE */
	uint32_t buffers;		/* [[buffer(n)]] the function uses */
	uint32_t textures;		/* [[texture(n)]] */
	uint32_t samplers;		/* [[sampler(n)]] (and 16 + i for constexpr samplers) */
	uint32_t vertex_inputs;		/* [[attribute(n)]] */
	unsigned nvaryings;		/* vertex outputs / fragment inputs besides the position */
	struct sweetmtl_varying varyings[SWEETMTL_MAX_VARYINGS];
	uint32_t color_outputs;		/* fragment [[color(n)]] */
	bool writes_depth, discards, uses_instance_id, uses_vertex_id;
	unsigned nconst_samplers;
	uint64_t const_sampler[8];	/* AIR's packed sampler state, for sampler 16 + i */
	unsigned local_size[3];		/* kernels */
	void *constdata;		/* globals in constant memory (malloc'd, the caller frees) */
	unsigned constdata_size;
	char entry[128];
};

/*
 * Translates `name` of the bitcode. For a fragment function pass the vertex function's info as `vs` (varyings
 * by name). NULL and a message in err on failure.
 */
struct nir_shader *sweetmtl_air_to_nir(const void *bitcode, size_t size, const char *name, sweetmtl_fc_lookup fc,
				       void *fc_user, const struct sweetmtl_shader_info *vs,
				       const struct nir_shader_compiler_options *options, struct sweetmtl_shader_info *info,
				       char *err, size_t errsize);

#ifdef __cplusplus
}
#endif

#endif
