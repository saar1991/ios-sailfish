/*
 * SweetMetal: AIR (Metal's LLVM bitcode) to NIR. See sweetmtl_air.h for the interface.
 *
 * Written against the LLVM C API (the shim's LLVM 19 is built without RTTI; llvmpipe uses the same API).
 * Steps:
 *  1. parse the bitcode; the entry function is the one !air.vertex / !air.fragment / !air.kernel names;
 *  2. function constants: their initializer globals (section air.fc_initializer, !air.function_constants)
 *     get the app's values, air.normalize_function_constant_predicate(x) becomes x != 0, and globalopt runs
 *     the static constructor that copies them into the globals the code reads (and the __metal_implicit_fc_pred
 *     globals that switch arguments and outputs on and off);
 *  3. every other function is internal: inline, sroa, instcombine, simplifycfg, gvn, adce, globaldce;
 *  4. the entry is walked block by block (reverse post order) into NIR with unstructured control flow:
 *     LLVM blocks become NIR blocks joined by gotos, a phi is a function_temp variable stored at the end of each
 *     predecessor; nir_lower_goto_ifs + nir_lower_vars_to_ssa make it ordinary structured SSA;
 *  5. device/constant pointers are 64-bit GPU addresses (base from constant buffer 0, GEPs add DataLayout
 *     offsets, loads/stores are load_global(_constant)/store_global); textures and samplers are bindings.
 */
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <llvm-c/BitReader.h>
#include <llvm-c/Core.h>
#include <llvm-c/Error.h>
#include <llvm-c/Target.h>
#include <llvm-c/Transforms/PassBuilder.h>

#include "compiler/nir/nir.h"
#include "compiler/nir/nir_builder.h"
#include "util/half_float.h"
#include "util/hash_table.h"
#include "util/set.h"
#include "util/ralloc.h"

#include "sweetmtl_air.h"

/* ------------------------------------------------------------------------------------------------ values */

enum vkind { V_DEF, V_AGG, V_TEX, V_SMP, V_UNDEF };

struct val {
	enum vkind kind;
	nir_def *def;
	unsigned n;		/* aggregate */
	struct val **e;
	int binding;		/* texture / sampler */
};

struct phi {
	LLVMValueRef inst;
	nir_variable *var;
};

struct out {
	int what;		/* 0 off, 1 position, 2 varying, 3 point size, 4 color, 5 depth, 6 clip distance */
	nir_variable *var;
	unsigned comps;
};

struct tr {
	LLVMContextRef lctx;
	LLVMModuleRef mod;
	LLVMTargetDataRef td;
	LLVMValueRef fn;
	nir_shader *s;
	nir_builder b;
	nir_function_impl *impl;
	struct hash_table *vals, *blocks, *ends;
	struct phi *phis;
	unsigned nphis, capphis;
	struct sweetmtl_shader_info *info;
	const struct sweetmtl_shader_info *vs;
	int stage;
	jmp_buf fail;
	char *err;
	size_t errsize;
	struct out outs[48];
	unsigned nouts;
	bool ret_is_struct;
	struct hash_table *globals; /* global -> offset+1 in constdata */
	uint8_t *cdata;
	unsigned csize, ccap;
	LLVMValueRef csamp[8];
	nir_variable *vtx_in[32];
};

static void __attribute__((noreturn, format(printf, 2, 3)))
fail(struct tr *t, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(t->err, t->errsize, fmt, ap);
	va_end(ap);
	longjmp(t->fail, 1);
}

static const char *
vname(LLVMValueRef v)
{
	size_t n = 0;
	const char *s = LLVMGetValueName2(v, &n);
	return s ? s : "";
}

static char *
inst_text(LLVMValueRef v)
{
	char *s = LLVMPrintValueToString(v);
	static char buf[200];
	snprintf(buf, sizeof(buf), "%s", s ? s : "?");
	LLVMDisposeMessage(s);
	char *p = buf;
	while (*p == ' ') {
		p++;
	}
	return p;
}

static struct val *
mkval(struct tr *t, enum vkind k)
{
	struct val *v = rzalloc(t->s, struct val);
	v->kind = k;
	return v;
}

static struct val *
defval(struct tr *t, nir_def *d)
{
	struct val *v = mkval(t, V_DEF);
	v->def = d;
	return v;
}

/* ------------------------------------------------------------------------------------------------ types */

static bool
is_fp(LLVMTypeRef ty)
{
	LLVMTypeKind k = LLVMGetTypeKind(ty);
	if (k == LLVMVectorTypeKind) {
		k = LLVMGetTypeKind(LLVMGetElementType(ty));
	}
	return k == LLVMFloatTypeKind || k == LLVMHalfTypeKind || k == LLVMDoubleTypeKind;
}

static unsigned
ptr_bits(LLVMTypeRef ty)
{
	unsigned as = LLVMGetPointerAddressSpace(ty);
	return as == 1 || as == 2 ? 64 : 32;
}

static unsigned
scalar_bits(struct tr *t, LLVMTypeRef ty)
{
	switch (LLVMGetTypeKind(ty)) {
	case LLVMHalfTypeKind:
		return 16;
	case LLVMFloatTypeKind:
		return 32;
	case LLVMDoubleTypeKind:
		return 64;
	case LLVMIntegerTypeKind:
		return LLVMGetIntTypeWidth(ty);
	case LLVMPointerTypeKind:
		return ptr_bits(ty);
	case LLVMVectorTypeKind:
		return scalar_bits(t, LLVMGetElementType(ty));
	default:
		fail(t, "type kind %d is not a scalar", LLVMGetTypeKind(ty));
	}
}

static unsigned
type_comps(LLVMTypeRef ty)
{
	return LLVMGetTypeKind(ty) == LLVMVectorTypeKind ? LLVMGetVectorSize(ty) : 1;
}

static bool
is_agg(LLVMTypeRef ty)
{
	LLVMTypeKind k = LLVMGetTypeKind(ty);
	return k == LLVMStructTypeKind || k == LLVMArrayTypeKind;
}

static unsigned
agg_count(LLVMTypeRef ty)
{
	return LLVMGetTypeKind(ty) == LLVMStructTypeKind ? LLVMCountStructElementTypes(ty) : (unsigned)LLVMGetArrayLength2(ty);
}

static LLVMTypeRef
agg_elem(LLVMTypeRef ty, unsigned i)
{
	return LLVMGetTypeKind(ty) == LLVMStructTypeKind ? LLVMStructGetTypeAtIndex(ty, i) : LLVMGetElementType(ty);
}

static uint64_t
agg_offset(struct tr *t, LLVMTypeRef ty, unsigned i)
{
	if (LLVMGetTypeKind(ty) == LLVMStructTypeKind) {
		return LLVMOffsetOfElement(t->td, ty, i);
	}
	return (uint64_t)i * LLVMABISizeOfType(t->td, LLVMGetElementType(ty));
}

static const struct glsl_type *
glsl_of(struct tr *t, LLVMTypeRef ty)
{
	unsigned bits = scalar_bits(t, ty), n = type_comps(ty);
	LLVMTypeRef sc = LLVMGetTypeKind(ty) == LLVMVectorTypeKind ? LLVMGetElementType(ty) : ty;
	enum glsl_base_type bt;
	if (is_fp(sc)) {
		bt = bits == 16 ? GLSL_TYPE_FLOAT16 : GLSL_TYPE_FLOAT;
	} else if (bits == 1) {
		bt = GLSL_TYPE_BOOL;
	} else {
		bt = bits == 8 ? GLSL_TYPE_UINT8 : bits == 16 ? GLSL_TYPE_UINT16 : bits == 64 ? GLSL_TYPE_UINT64 : GLSL_TYPE_UINT;
	}
	return glsl_vector_type(bt, n);
}

/* ------------------------------------------------------------------------------------------------ metadata */

static unsigned
md_n(LLVMValueRef md)
{
	return md && LLVMIsAMDNode(md) ? LLVMGetMDNodeNumOperands(md) : 0;
}

static LLVMValueRef
md_op(LLVMValueRef md, unsigned i)
{
	unsigned n = md_n(md);
	if (i >= n) {
		return NULL;
	}
	LLVMValueRef *ops = malloc(sizeof(*ops) * n);
	LLVMGetMDNodeOperands(md, ops);
	LLVMValueRef r = ops[i];
	free(ops);
	return r;
}

static const char *
md_str(LLVMValueRef v, unsigned *len)
{
	unsigned l = 0;
	const char *s = v ? LLVMGetMDString(v, &l) : NULL;
	if (len) {
		*len = l;
	}
	return s;
}

static bool
md_streq(LLVMValueRef v, const char *s)
{
	unsigned l = 0;
	const char *m = md_str(v, &l);
	return m != NULL && l == strlen(s) && memcmp(m, s, l) == 0;
}

static bool
md_int(LLVMValueRef v, int64_t *out)
{
	if (v == NULL || !LLVMIsAConstantInt(v)) {
		return false;
	}
	*out = LLVMConstIntGetSExtValue(v);
	return true;
}

/* index of operand string `key` in node, or -1 */
static int
md_find(LLVMValueRef node, const char *key)
{
	unsigned n = md_n(node);
	for (unsigned i = 0; i < n; i++) {
		if (md_streq(md_op(node, i), key)) {
			return (int)i;
		}
	}
	return -1;
}

static int64_t
md_key_int(LLVMValueRef node, const char *key, int64_t dflt)
{
	int i = md_find(node, key);
	int64_t v;
	return i >= 0 && md_int(md_op(node, i + 1), &v) ? v : dflt;
}

static void
md_key_str(LLVMValueRef node, const char *key, char *out, size_t size)
{
	int i = md_find(node, key);
	unsigned l = 0;
	const char *s = i >= 0 ? md_str(md_op(node, i + 1), &l) : NULL;
	snprintf(out, size, "%.*s", s ? (int)l : 0, s ? s : "");
}

/* the value of a __metal_implicit_fc_pred global, after globalopt (true when unknown) */
static bool
pred_on(LLVMValueRef node)
{
	int i = md_find(node, "air.function_constant");
	if (i < 0) {
		return true;
	}
	LLVMValueRef p = md_op(node, i + 1);
	LLVMValueRef gv = md_op(p, 0);
	if (gv == NULL || !LLVMIsAGlobalVariable(gv)) {
		return true;
	}
	LLVMValueRef init = LLVMGetInitializer(gv);
	if (init == NULL || !LLVMIsAConstantInt(init)) {
		return true;
	}
	return LLVMConstIntGetZExtValue(init) != 0;
}

/* ------------------------------------------------------------------------------------------------ constants */

static struct val *get(struct tr *t, LLVMValueRef v);

static nir_def *
imm(struct tr *t, LLVMTypeRef ty, LLVMValueRef c)
{
	nir_builder *b = &t->b;
	unsigned bits = scalar_bits(t, ty);
	if (c == NULL || LLVMIsUndef(c) || LLVMIsPoison(c)) {
		return nir_undef(b, 1, bits);
	}
	if (LLVMIsAConstantInt(c)) {
		return bits == 1 ? nir_imm_bool(b, LLVMConstIntGetZExtValue(c) != 0)
				 : nir_imm_intN_t(b, (int64_t)LLVMConstIntGetZExtValue(c), bits);
	}
	if (LLVMIsAConstantFP(c)) {
		LLVMBool loses = 0;
		return nir_imm_floatN_t(b, LLVMConstRealGetDouble(c, &loses), bits);
	}
	if (LLVMIsAConstantPointerNull(c)) {
		return nir_imm_intN_t(b, 0, bits);
	}
	fail(t, "constant %s", inst_text(c));
}

static uint32_t
add_global(struct tr *t, LLVMValueRef gv)
{
	struct hash_entry *he = _mesa_hash_table_search(t->globals, gv);
	if (he) {
		return (uint32_t)(uintptr_t)he->data - 1;
	}
	LLVMValueRef init = LLVMGetInitializer(gv);
	if (init == NULL || LLVMGetPointerAddressSpace(LLVMTypeOf(gv)) != 2) {
		fail(t, "global %s: only initialized constant-memory globals", vname(gv));
	}
	LLVMTypeRef ty = LLVMGlobalGetValueType(gv);
	unsigned size = (unsigned)LLVMABISizeOfType(t->td, ty);
	unsigned off = (t->csize + 15) & ~15u;
	if (off + size > t->ccap) {
		t->ccap = MAX2(t->ccap * 2, off + size + 256);
		t->cdata = realloc(t->cdata, t->ccap);
	}
	memset(t->cdata + t->csize, 0, off + size - t->csize);
	/* write the initializer's bytes */
	struct {
		LLVMValueRef c;
		LLVMTypeRef ty;
		unsigned off;
	} stack[256];
	int sp = 0;
	stack[sp++] = (typeof(stack[0])){init, ty, off};
	while (sp > 0) {
		typeof(stack[0]) e = stack[--sp];
		if (LLVMIsAConstantAggregateZero(e.c) || LLVMIsUndef(e.c) || LLVMIsPoison(e.c)) {
			continue;
		}
		LLVMTypeKind k = LLVMGetTypeKind(e.ty);
		if (k == LLVMStructTypeKind || k == LLVMArrayTypeKind || k == LLVMVectorTypeKind) {
			unsigned n = k == LLVMVectorTypeKind ? LLVMGetVectorSize(e.ty) : agg_count(e.ty);
			for (unsigned i = 0; i < n && sp < 255; i++) {
				LLVMTypeRef et = k == LLVMVectorTypeKind ? LLVMGetElementType(e.ty) : agg_elem(e.ty, i);
				LLVMValueRef ec = LLVMGetAggregateElement(e.c, i);
				unsigned eo = k == LLVMVectorTypeKind ? i * (unsigned)LLVMABISizeOfType(t->td, et)
								      : (unsigned)agg_offset(t, e.ty, i);
				stack[sp++] = (typeof(stack[0])){ec, et, e.off + eo};
			}
			continue;
		}
		uint64_t bitsv = 0;
		unsigned bytes = (unsigned)LLVMABISizeOfType(t->td, e.ty);
		if (LLVMIsAConstantInt(e.c)) {
			bitsv = LLVMConstIntGetZExtValue(e.c);
		} else if (LLVMIsAConstantFP(e.c)) {
			LLVMBool loses = 0;
			double d = LLVMConstRealGetDouble(e.c, &loses);
			if (k == LLVMFloatTypeKind) {
				float f = (float)d;
				memcpy(&bitsv, &f, 4);
			} else if (k == LLVMHalfTypeKind) {
				bitsv = _mesa_float_to_half((float)d);
			} else {
				memcpy(&bitsv, &d, 8);
			}
		} else {
			fail(t, "global %s: initializer %s", vname(gv), inst_text(e.c));
		}
		memcpy(t->cdata + e.off, &bitsv, MIN2(bytes, 8));
	}
	t->csize = off + size;
	_mesa_hash_table_insert(t->globals, gv, (void *)(uintptr_t)(off + 1));
	return off;
}

static nir_def *
cb0_addr(struct tr *t, unsigned offset)
{
	nir_builder *b = &t->b;
	nir_def *v = nir_load_ubo(b, 2, 32, nir_imm_int(b, 0), nir_imm_int(b, offset), .align_mul = 8,
				  .range = SWEETMTL_CB0_SIZE);
	return nir_pack_64_2x32(b, v);
}

static nir_def *gep_offset(struct tr *t, LLVMTypeRef src, LLVMValueRef *idx, unsigned n, unsigned ptrbits);

static struct val *
constant(struct tr *t, LLVMValueRef c)
{
	LLVMTypeRef ty = LLVMTypeOf(c);
	nir_builder *b = &t->b;
	if (LLVMIsAGlobalVariable(c)) {
		/* a constexpr sampler, or constant data */
		for (unsigned i = 0; i < t->info->nconst_samplers; i++) {
			if (t->csamp[i] == c) {
				struct val *v = mkval(t, V_SMP);
				v->binding = SWEETMTL_CONST_SAMPLER_BASE + i;
				return v;
			}
		}
		uint32_t off = add_global(t, c);
		return defval(t, nir_iadd_imm(b, cb0_addr(t, SWEETMTL_CB0_CONSTDATA), off));
	}
	if (LLVMIsAConstantExpr(c)) {
		LLVMOpcode op = LLVMGetConstOpcode(c);
		if (op == LLVMGetElementPtr) {
			struct val *base = get(t, LLVMGetOperand(c, 0));
			unsigned n = LLVMGetNumOperands(c) - 1;
			LLVMValueRef idx[16];
			for (unsigned i = 0; i < n && i < 16; i++) {
				idx[i] = LLVMGetOperand(c, i + 1);
			}
			return defval(t, nir_iadd(b, base->def, gep_offset(t, LLVMGetGEPSourceElementType(c), idx, n, base->def->bit_size)));
		}
		if (op == LLVMAddrSpaceCast || op == LLVMBitCast) {
			return get(t, LLVMGetOperand(c, 0));
		}
		fail(t, "constant expression %s", inst_text(c));
	}
	if (is_agg(ty)) {
		struct val *v = mkval(t, V_AGG);
		v->n = agg_count(ty);
		v->e = rzalloc_array(t->s, struct val *, v->n);
		for (unsigned i = 0; i < v->n; i++) {
			LLVMTypeRef et = agg_elem(ty, i);
			if (LLVMIsAConstantAggregateZero(c) || LLVMIsUndef(c) || LLVMIsPoison(c)) {
				v->e[i] = constant(t, LLVMIsUndef(c) || LLVMIsPoison(c) ? LLVMGetUndef(et) : LLVMConstNull(et));
			} else {
				v->e[i] = constant(t, LLVMGetAggregateElement(c, i));
			}
		}
		return v;
	}
	if (LLVMGetTypeKind(ty) == LLVMVectorTypeKind) {
		unsigned n = LLVMGetVectorSize(ty);
		LLVMTypeRef et = LLVMGetElementType(ty);
		nir_def *comp[16];
		for (unsigned i = 0; i < n && i < 16; i++) {
			LLVMValueRef ec;
			if (LLVMIsAConstantAggregateZero(c)) {
				ec = LLVMConstNull(et);
			} else if (LLVMIsUndef(c) || LLVMIsPoison(c)) {
				ec = NULL;
			} else if (LLVMIsAConstantDataSequential(c)) {
				ec = LLVMGetAggregateElement(c, i);
			} else {
				ec = LLVMGetOperand(c, i);
			}
			comp[i] = imm(t, et, ec);
		}
		return defval(t, nir_vec(b, comp, n));
	}
	if (LLVMIsAConstantAggregateZero(c)) {
		return defval(t, imm(t, ty, LLVMConstNull(ty)));
	}
	return defval(t, imm(t, ty, c));
}

static struct val *
get(struct tr *t, LLVMValueRef v)
{
	struct hash_entry *he = _mesa_hash_table_search(t->vals, v);
	if (he) {
		return he->data;
	}
	if (LLVMIsConstant(v)) {
		/* constants are built where they are used (no caching: dominance) */
		return constant(t, v);
	}
	fail(t, "value used before its definition: %s", inst_text(v));
}

static nir_def *
getd(struct tr *t, LLVMValueRef v)
{
	struct val *x = get(t, v);
	if (x->kind == V_UNDEF) {
		LLVMTypeRef ty = LLVMTypeOf(v);
		return nir_undef(&t->b, type_comps(ty), scalar_bits(t, ty));
	}
	if (x->kind != V_DEF) {
		fail(t, "not a plain value: %s", inst_text(v));
	}
	return x->def;
}

static void
set(struct tr *t, LLVMValueRef inst, struct val *v)
{
	_mesa_hash_table_insert(t->vals, inst, v);
}

/* ------------------------------------------------------------------------------------------------ memory */

static nir_def *
gep_offset(struct tr *t, LLVMTypeRef src, LLVMValueRef *idx, unsigned n, unsigned ptrbits)
{
	nir_builder *b = &t->b;
	nir_def *off = nir_imm_intN_t(b, 0, ptrbits);
	LLVMTypeRef cur = src;
	for (unsigned i = 0; i < n; i++) {
		if (i == 0) {
			/* the first index steps over whole source elements */
			uint64_t size = LLVMABISizeOfType(t->td, src);
			if (LLVMIsAConstantInt(idx[i])) {
				off = nir_iadd_imm(b, off, (int64_t)size * LLVMConstIntGetSExtValue(idx[i]));
			} else {
				nir_def *x = nir_i2iN(b, getd(t, idx[i]), ptrbits);
				off = nir_iadd(b, off, nir_imul_imm(b, x, size));
			}
			continue;
		}
		LLVMTypeKind k = LLVMGetTypeKind(cur);
		if (k == LLVMStructTypeKind) {
			unsigned f = (unsigned)LLVMConstIntGetZExtValue(idx[i]);
			off = nir_iadd_imm(b, off, (int64_t)LLVMOffsetOfElement(t->td, cur, f));
			cur = LLVMStructGetTypeAtIndex(cur, f);
		} else if (k == LLVMArrayTypeKind || k == LLVMVectorTypeKind) {
			LLVMTypeRef et = LLVMGetElementType(cur);
			uint64_t size = LLVMABISizeOfType(t->td, et);
			if (LLVMIsAConstantInt(idx[i])) {
				off = nir_iadd_imm(b, off, (int64_t)size * LLVMConstIntGetSExtValue(idx[i]));
			} else {
				nir_def *x = nir_i2iN(b, getd(t, idx[i]), ptrbits);
				off = nir_iadd(b, off, nir_imul_imm(b, x, size));
			}
			cur = et;
		} else {
			fail(t, "GEP into type kind %d", k);
		}
	}
	return off;
}

/* loads of a value of type ty at addr (aggregates element by element) */
static struct val *
load_mem(struct tr *t, LLVMTypeRef ty, nir_def *addr, unsigned as, unsigned align)
{
	nir_builder *b = &t->b;
	if (is_agg(ty)) {
		struct val *v = mkval(t, V_AGG);
		v->n = agg_count(ty);
		v->e = rzalloc_array(t->s, struct val *, v->n);
		for (unsigned i = 0; i < v->n; i++) {
			uint64_t o = agg_offset(t, ty, i);
			unsigned a = (unsigned)MIN2(align, (o & (~o + 1)) ? (unsigned)(o & (~o + 1)) : align);
			v->e[i] = load_mem(t, agg_elem(ty, i), nir_iadd_imm(b, addr, (int64_t)o), as, MAX2(a, 1));
		}
		return v;
	}
	if (as != 1 && as != 2) {
		fail(t, "load from address space %u", as);
	}
	unsigned bits = scalar_bits(t, ty), n = type_comps(ty);
	bool b1 = bits == 1;
	if (b1) {
		bits = 8;
	}
	if (LLVMGetTypeKind(ty) == LLVMPointerTypeKind) {
		bits = 64;
	}
	nir_def *d = as == 2 ? nir_load_global_constant(b, n, bits, addr, .align_mul = MAX2(align, 1))
			     : nir_load_global(b, n, bits, addr, .align_mul = MAX2(align, 1));
	if (b1) {
		d = nir_ine_imm(b, d, 0);
	}
	return defval(t, d);
}

static void
store_mem(struct tr *t, struct val *v, LLVMTypeRef ty, nir_def *addr, unsigned as, unsigned align)
{
	nir_builder *b = &t->b;
	if (is_agg(ty)) {
		for (unsigned i = 0; i < v->n; i++) {
			store_mem(t, v->e[i], agg_elem(ty, i), nir_iadd_imm(b, addr, (int64_t)agg_offset(t, ty, i)), as, 1);
		}
		return;
	}
	if (as != 1) {
		fail(t, "store to address space %u", as);
	}
	nir_def *d = v->kind == V_DEF ? v->def : nir_undef(b, type_comps(ty), scalar_bits(t, ty));
	if (d->bit_size == 1) {
		d = nir_b2iN(b, d, 8);
	}
	nir_store_global(b, d, addr, .align_mul = MAX2(align, 1), .write_mask = nir_component_mask(d->num_components));
}

/* ------------------------------------------------------------------------------------------------ calls */

/* "air.fast_fmax.v3f16" -> op "fmax" */
static bool
air_op(const char *fname, char *op, size_t opsize, char *rest, size_t restsize)
{
	if (strncmp(fname, "air.", 4) != 0) {
		return false;
	}
	const char *p = fname + 4;
	if (strncmp(p, "fast_", 5) == 0) {
		p += 5;
	}
	const char *dot = strchr(p, '.');
	size_t n = dot ? (size_t)(dot - p) : strlen(p);
	snprintf(op, opsize, "%.*s", (int)n, p);
	snprintf(rest, restsize, "%s", dot ? dot + 1 : "");
	return true;
}

static nir_def *
conv(struct tr *t, nir_def *x, char sk, char dk, unsigned dbits)
{
	nir_builder *b = &t->b;
	if (dk == 'f') {
		if (sk == 'f') {
			return nir_f2fN(b, x, dbits);
		}
		if (x->bit_size == 1) {
			return nir_b2fN(b, x, dbits);
		}
		return sk == 's' ? nir_i2fN(b, x, dbits) : nir_u2fN(b, x, dbits);
	}
	if (dbits == 1) {
		return sk == 'f' ? nir_fneu_imm(b, x, 0.0) : nir_ine_imm(b, x, 0);
	}
	if (sk == 'f') {
		return dk == 's' ? nir_f2iN(b, x, dbits) : nir_f2uN(b, x, dbits);
	}
	if (x->bit_size == 1) {
		return nir_b2iN(b, x, dbits);
	}
	return sk == 's' ? nir_i2iN(b, x, dbits) : nir_u2uN(b, x, dbits);
}

static nir_def *
broadcast(nir_builder *b, nir_def *x, unsigned n)
{
	if (x->num_components == n) {
		return x;
	}
	nir_def *c[16];
	for (unsigned i = 0; i < n; i++) {
		c[i] = nir_channel(b, x, 0);
	}
	return nir_vec(b, c, n);
}

static int
tex_binding(struct tr *t, LLVMValueRef v, enum vkind want)
{
	struct val *x = get(t, v);
	if (x->kind != want) {
		fail(t, "%s is not a %s", inst_text(v), want == V_TEX ? "texture" : "sampler");
	}
	return x->binding;
}

/* the texture intrinsics (argument layouts from VectorKit's AIR, iOS 16) */
static struct val *
texcall(struct tr *t, const char *op, const char *rest, LLVMValueRef call, LLVMValueRef *a, unsigned na, LLVMTypeRef rty)
{
	nir_builder *b = &t->b;
	bool depth = strstr(op, "depth") != NULL;
	bool cube = strstr(op, "cube") != NULL;
	bool compare = strncmp(op, "sample_compare", 14) == 0;
	bool gather = strncmp(op, "gather", 6) == 0;
	bool read = strncmp(op, "read_texture", 12) == 0;
	bool sizeq = strncmp(op, "get_width", 9) == 0 || strncmp(op, "get_height", 10) == 0;
	int ti = tex_binding(t, a[0], V_TEX);
	unsigned dim = cube ? GLSL_SAMPLER_DIM_CUBE : GLSL_SAMPLER_DIM_2D;
	nir_tex_src srcs[8];
	unsigned ns = 0;
	nir_tex_instr *tex;
	if (sizeq) {
		tex = nir_tex_instr_create(b->shader, 1);
		tex->op = nir_texop_txs;
		tex->sampler_dim = dim;
		tex->texture_index = ti;
		tex->sampler_index = 0;
		tex->dest_type = nir_type_int32;
		tex->src[0] = nir_tex_src_for_ssa(nir_tex_src_lod, nir_u2u32(b, getd(t, a[1])));
		nir_def_init(&tex->instr, &tex->def, 2, 32);
		nir_builder_instr_insert(b, &tex->instr);
		return defval(t, nir_channel(b, &tex->def, op[4] == 'w' ? 0 : 1));
	}
	unsigned i = 1;
	int si = 0;
	if (!read) {
		si = tex_binding(t, a[i++], V_SMP);
	}
	if (depth && !read) {
		i++; /* i32 1 */
	}
	nir_def *coord = getd(t, a[i++]);
	nir_def *ref = NULL, *offset = NULL, *lod = NULL;
	bool level = false;
	int comp = 0;
	if (read) {
		lod = getd(t, a[i]);
	} else {
		if (compare) {
			ref = getd(t, a[i++]);
		}
		if (!cube) {
			i++; /* i1 */
			if (i < na) {
				offset = getd(t, a[i++]);
			}
		}
		if (gather) {
			if (!depth && i < na) {
				comp = LLVMIsAConstantInt(a[i]) ? (int)LLVMConstIntGetZExtValue(a[i]) : 0;
			}
		} else if (i + 1 < na) {
			level = LLVMIsAConstantInt(a[i]) && LLVMConstIntGetZExtValue(a[i]) != 0;
			lod = getd(t, a[i + 1]);
		}
	}
	srcs[ns++] = nir_tex_src_for_ssa(nir_tex_src_coord, read ? nir_i2i32(b, coord) : nir_f2f32(b, coord));
	if (ref) {
		srcs[ns++] = nir_tex_src_for_ssa(nir_tex_src_comparator, nir_f2f32(b, ref));
	}
	if (offset && !(nir_def_instr(offset)->type == nir_instr_type_load_const &&
			nir_const_value_as_uint(nir_instr_as_load_const(nir_def_instr(offset))->value[0], 32) == 0 &&
			nir_const_value_as_uint(nir_instr_as_load_const(nir_def_instr(offset))->value[1], 32) == 0)) {
		srcs[ns++] = nir_tex_src_for_ssa(nir_tex_src_offset, nir_i2i32(b, offset));
	}
	nir_texop top;
	if (read) {
		top = nir_texop_txf;
		srcs[ns++] = nir_tex_src_for_ssa(nir_tex_src_lod, nir_u2u32(b, lod));
	} else if (gather) {
		top = nir_texop_tg4;
	} else if (t->stage != MESA_SHADER_FRAGMENT || level) {
		top = nir_texop_txl;
		srcs[ns++] = nir_tex_src_for_ssa(nir_tex_src_lod, lod ? nir_f2f32(b, lod) : nir_imm_float(b, 0));
	} else if (lod && !(nir_def_instr(lod)->type == nir_instr_type_load_const &&
			    nir_const_value_as_float(nir_instr_as_load_const(nir_def_instr(lod))->value[0], lod->bit_size) == 0.0)) {
		top = nir_texop_txb;
		srcs[ns++] = nir_tex_src_for_ssa(nir_tex_src_bias, nir_f2f32(b, lod));
	} else {
		top = nir_texop_tex;
	}
	tex = nir_tex_instr_create(b->shader, ns);
	tex->op = top;
	tex->sampler_dim = dim;
	tex->is_shadow = compare;
	tex->is_new_style_shadow = compare;
	tex->coord_components = cube ? 3 : 2;
	tex->texture_index = ti;
	tex->sampler_index = si;
	tex->component = comp;
	tex->dest_type = read && strstr(rest, "i32") ? (strstr(rest, ".u.") ? nir_type_uint32 : nir_type_int32) : nir_type_float32;
	for (unsigned k = 0; k < ns; k++) {
		tex->src[k] = srcs[k];
	}
	nir_def_init(&tex->instr, &tex->def, nir_tex_instr_dest_size(tex), 32);
	nir_builder_instr_insert(b, &tex->instr);
	t->info->textures |= 1u << ti;
	if (!read) {
		t->info->samplers |= 1u << si;
	}
	/* result: { value, i8 residency } or the value */
	LLVMTypeRef vt = LLVMGetTypeKind(rty) == LLVMStructTypeKind ? LLVMStructGetTypeAtIndex(rty, 0) : rty;
	unsigned n = type_comps(vt), bits = scalar_bits(t, vt);
	nir_def *r = nir_trim_vector(b, &tex->def, MIN2(n, tex->def.num_components));
	if (r->num_components < n) {
		r = nir_pad_vector(b, r, n);
	}
	if (is_fp(vt)) {
		r = nir_f2fN(b, r, bits);
	} else if (bits != 32) {
		r = nir_u2uN(b, r, bits);
	}
	if (LLVMGetTypeKind(rty) == LLVMStructTypeKind) {
		struct val *v = mkval(t, V_AGG);
		v->n = 2;
		v->e = rzalloc_array(t->s, struct val *, 2);
		v->e[0] = defval(t, r);
		v->e[1] = defval(t, nir_imm_intN_t(b, 1, scalar_bits(t, LLVMStructGetTypeAtIndex(rty, 1))));
		return v;
	}
	return defval(t, r);
}

static struct val *
call(struct tr *t, LLVMValueRef inst)
{
	nir_builder *b = &t->b;
	LLVMValueRef callee = LLVMGetCalledValue(inst);
	const char *fname = vname(callee);
	unsigned na = LLVMGetNumArgOperands(inst);
	LLVMValueRef a[16];
	for (unsigned i = 0; i < na && i < 16; i++) {
		a[i] = LLVMGetOperand(inst, i);
	}
	LLVMTypeRef rty = LLVMTypeOf(inst);
	char op[64], rest[96];
	if (strncmp(fname, "llvm.", 5) == 0) {
		const char *n = fname + 5;
		if (!strncmp(n, "assume", 6) || !strncmp(n, "lifetime", 8) || !strncmp(n, "experimental.noalias", 20) ||
		    !strncmp(n, "dbg.", 4)) {
			return NULL;
		}
		nir_def *x = na > 0 ? getd(t, a[0]) : NULL, *y = na > 1 ? getd(t, a[1]) : NULL;
		if (!strncmp(n, "fabs", 4)) return defval(t, nir_fabs(b, x));
		if (!strncmp(n, "maxnum", 6) || !strncmp(n, "maximum", 7)) return defval(t, nir_fmax(b, x, y));
		if (!strncmp(n, "minnum", 6) || !strncmp(n, "minimum", 7)) return defval(t, nir_fmin(b, x, y));
		if (!strncmp(n, "fma", 3) || !strncmp(n, "fmuladd", 7)) return defval(t, nir_ffma(b, x, y, getd(t, a[2])));
		if (!strncmp(n, "floor", 5)) return defval(t, nir_ffloor(b, x));
		if (!strncmp(n, "ceil", 4)) return defval(t, nir_fceil(b, x));
		if (!strncmp(n, "trunc", 5)) return defval(t, nir_ftrunc(b, x));
		if (!strncmp(n, "rint", 4) || !strncmp(n, "roundeven", 9) || !strncmp(n, "nearbyint", 9)) return defval(t, nir_fround_even(b, x));
		if (!strncmp(n, "sqrt", 4)) return defval(t, nir_fsqrt(b, x));
		if (!strncmp(n, "copysign", 8)) return defval(t, nir_fmul(b, nir_fabs(b, x), nir_fsign(b, y)));
		if (!strncmp(n, "umin", 4)) return defval(t, nir_umin(b, x, y));
		if (!strncmp(n, "umax", 4)) return defval(t, nir_umax(b, x, y));
		if (!strncmp(n, "smin", 4)) return defval(t, nir_imin(b, x, y));
		if (!strncmp(n, "smax", 4)) return defval(t, nir_imax(b, x, y));
		if (!strncmp(n, "abs", 3)) return defval(t, nir_iabs(b, x));
		if (!strncmp(n, "ctpop", 5)) return defval(t, nir_u2uN(b, nir_bit_count(b, x), x->bit_size));
		if (!strncmp(n, "exp2", 4)) return defval(t, nir_fexp2(b, x));
		if (!strncmp(n, "log2", 4)) return defval(t, nir_flog2(b, x));
		if (!strncmp(n, "sin", 3)) return defval(t, nir_fsin(b, x));
		if (!strncmp(n, "cos", 3)) return defval(t, nir_fcos(b, x));
		if (!strncmp(n, "pow", 3)) return defval(t, nir_fpow(b, x, y));
		fail(t, "LLVM intrinsic %s", fname);
	}
	if (!air_op(fname, op, sizeof(op), rest, sizeof(rest))) {
		fail(t, "call to %s (not inlined)", fname);
	}
	if (strstr(op, "texture") || strstr(op, "depth")) {
		if (!strcmp(op, "write_texture_2d")) {
			fail(t, "%s (texture writes are not supported yet)", fname);
		}
		return texcall(t, op, rest, inst, a, na, rty);
	}
	if (!strcmp(op, "discard_fragment")) {
		nir_terminate(b);
		t->info->discards = true;
		return NULL;
	}
	if (!strcmp(op, "normalize_function_constant_predicate")) {
		return defval(t, nir_b2iN(b, nir_ine_imm(b, getd(t, a[0]), 0), scalar_bits(t, rty)));
	}
	nir_def *x = na > 0 ? getd(t, a[0]) : NULL, *y = na > 1 ? getd(t, a[1]) : NULL, *z = na > 2 ? getd(t, a[2]) : NULL;
	bool sgn = strstr(rest, "s.") == rest; /* clamp.s.i32, extract_bits.s.i32 */
	if (!strcmp(op, "convert")) {
		/* convert.<dst kind>.<dst type>.<src kind>.<src type> */
		char dk = rest[0], sk = 0;
		const char *p = strchr(rest, '.');
		p = p ? strchr(p + 1, '.') : NULL;
		sk = p ? p[1] : 'f';
		return defval(t, conv(t, x, sk, dk, scalar_bits(t, rty)));
	}
	if (!strcmp(op, "dot")) return defval(t, nir_fdot(b, x, y));
	if (!strcmp(op, "mix")) return defval(t, nir_flrp(b, x, y, broadcast(b, z, x->num_components)));
	if (!strcmp(op, "clamp")) {
		if (!is_fp(rty)) {
			return defval(t, sgn ? nir_imin(b, nir_imax(b, x, y), z) : nir_umin(b, nir_umax(b, x, y), z));
		}
		return defval(t, nir_fmin(b, nir_fmax(b, x, broadcast(b, y, x->num_components)), broadcast(b, z, x->num_components)));
	}
	if (!strcmp(op, "saturate")) return defval(t, nir_fsat(b, x));
	if (!strcmp(op, "pow") || !strcmp(op, "powr")) return defval(t, nir_fpow(b, x, y));
	if (!strcmp(op, "rsqrt")) return defval(t, nir_frsq(b, x));
	if (!strcmp(op, "sqrt")) return defval(t, nir_fsqrt(b, x));
	if (!strcmp(op, "fmin") || !strcmp(op, "min")) return defval(t, is_fp(rty) ? nir_fmin(b, x, y) : sgn ? nir_imin(b, x, y) : nir_umin(b, x, y));
	if (!strcmp(op, "fmax") || !strcmp(op, "max")) return defval(t, is_fp(rty) ? nir_fmax(b, x, y) : sgn ? nir_imax(b, x, y) : nir_umax(b, x, y));
	if (!strcmp(op, "fmin3")) return defval(t, nir_fmin(b, nir_fmin(b, x, y), z));
	if (!strcmp(op, "fmax3")) return defval(t, nir_fmax(b, nir_fmax(b, x, y), z));
	if (!strcmp(op, "fmedian3")) return defval(t, nir_fmax(b, nir_fmin(b, x, y), nir_fmin(b, nir_fmax(b, x, y), z)));
	if (!strcmp(op, "fabs") || !strcmp(op, "abs")) return defval(t, is_fp(rty) ? nir_fabs(b, x) : nir_iabs(b, x));
	if (!strcmp(op, "sign")) return defval(t, nir_fsign(b, x));
	if (!strcmp(op, "floor")) return defval(t, nir_ffloor(b, x));
	if (!strcmp(op, "ceil")) return defval(t, nir_fceil(b, x));
	if (!strcmp(op, "trunc")) return defval(t, nir_ftrunc(b, x));
	if (!strcmp(op, "fract")) return defval(t, nir_ffract(b, x));
	if (!strcmp(op, "rint")) return defval(t, nir_fround_even(b, x));
	if (!strcmp(op, "round")) return defval(t, nir_ffloor(b, nir_fadd(b, x, nir_imm_floatN_t(b, 0.5, x->bit_size))));
	if (!strcmp(op, "fmod")) return defval(t, nir_fsub(b, x, nir_fmul(b, y, nir_ftrunc(b, nir_fdiv(b, x, y)))));
	if (!strcmp(op, "log2")) return defval(t, nir_flog2(b, x));
	if (!strcmp(op, "log")) return defval(t, nir_fmul_imm(b, nir_flog2(b, x), 0.69314718055994530942));
	if (!strcmp(op, "exp2")) return defval(t, nir_fexp2(b, x));
	if (!strcmp(op, "exp")) return defval(t, nir_fexp2(b, nir_fmul_imm(b, x, 1.44269504088896340736)));
	if (!strcmp(op, "sin")) return defval(t, nir_fsin(b, x));
	if (!strcmp(op, "cos")) return defval(t, nir_fcos(b, x));
	if (!strcmp(op, "dfdx")) return defval(t, nir_ddx(b, x));
	if (!strcmp(op, "dfdy")) return defval(t, nir_ddy(b, x));
	if (!strcmp(op, "fwidth")) return defval(t, nir_fadd(b, nir_fabs(b, nir_ddx(b, x)), nir_fabs(b, nir_ddy(b, x))));
	if (!strcmp(op, "is_uniform")) return defval(t, nir_imm_false(b)); /* "maybe not": always correct */
	if (!strcmp(op, "all")) {
		nir_def *r = nir_channel(b, x, 0);
		for (unsigned i = 1; i < x->num_components; i++) {
			r = nir_iand(b, r, nir_channel(b, x, i));
		}
		return defval(t, r);
	}
	if (!strcmp(op, "any")) {
		nir_def *r = nir_channel(b, x, 0);
		for (unsigned i = 1; i < x->num_components; i++) {
			r = nir_ior(b, r, nir_channel(b, x, i));
		}
		return defval(t, r);
	}
	if (!strcmp(op, "extract_bits")) return defval(t, sgn ? nir_ibitfield_extract(b, x, y, z) : nir_ubitfield_extract(b, x, y, z));
	if (!strcmp(op, "pack")) {
		nir_def *f = nir_f2f32(b, x);
		if (!strncmp(rest, "unorm2x16", 9)) return defval(t, nir_pack_unorm_2x16(b, f));
		if (!strncmp(rest, "snorm2x16", 9)) return defval(t, nir_pack_snorm_2x16(b, f));
		if (!strncmp(rest, "unorm4x8", 8)) return defval(t, nir_pack_unorm_4x8(b, f));
		if (!strncmp(rest, "snorm4x8", 8)) return defval(t, nir_pack_snorm_4x8(b, f));
	}
	if (!strcmp(op, "unpack")) {
		nir_def *r = NULL;
		if (!strncmp(rest, "unorm4x8", 8)) r = nir_unpack_unorm_4x8(b, x);
		if (!strncmp(rest, "snorm4x8", 8)) r = nir_unpack_snorm_4x8(b, x);
		if (!strncmp(rest, "unorm2x16", 9)) r = nir_unpack_unorm_2x16(b, x);
		if (!strncmp(rest, "snorm2x16", 9)) r = nir_unpack_snorm_2x16(b, x);
		if (r) return defval(t, nir_f2fN(b, r, scalar_bits(t, rty)));
	}
	fail(t, "AIR function %s", fname);
}

/* ------------------------------------------------------------------------------------------------ instructions */

static nir_def *
fcmp(nir_builder *b, LLVMRealPredicate p, nir_def *x, nir_def *y)
{
	switch (p) {
	case LLVMRealOEQ:
	case LLVMRealUEQ:
		return nir_feq(b, x, y);
	case LLVMRealONE:
	case LLVMRealUNE:
		return nir_fneu(b, x, y);
	case LLVMRealOLT:
	case LLVMRealULT:
		return nir_flt(b, x, y);
	case LLVMRealOGT:
	case LLVMRealUGT:
		return nir_flt(b, y, x);
	case LLVMRealOLE:
	case LLVMRealULE:
		return nir_fge(b, y, x);
	case LLVMRealOGE:
	case LLVMRealUGE:
		return nir_fge(b, x, y);
	case LLVMRealORD:
		return nir_iand(b, nir_feq(b, x, x), nir_feq(b, y, y));
	case LLVMRealUNO:
		return nir_ior(b, nir_fneu(b, x, x), nir_fneu(b, y, y));
	case LLVMRealPredicateTrue:
		return nir_imm_true(b);
	default:
		return nir_imm_false(b);
	}
}

static nir_def *
icmp(nir_builder *b, LLVMIntPredicate p, nir_def *x, nir_def *y)
{
	switch (p) {
	case LLVMIntEQ:
		return nir_ieq(b, x, y);
	case LLVMIntNE:
		return nir_ine(b, x, y);
	case LLVMIntUGT:
		return nir_ult(b, y, x);
	case LLVMIntUGE:
		return nir_uge(b, x, y);
	case LLVMIntULT:
		return nir_ult(b, x, y);
	case LLVMIntULE:
		return nir_uge(b, y, x);
	case LLVMIntSGT:
		return nir_ilt(b, y, x);
	case LLVMIntSGE:
		return nir_ige(b, x, y);
	case LLVMIntSLT:
		return nir_ilt(b, x, y);
	default:
		return nir_ige(b, y, x);
	}
}

/* 1-bit booleans: and/or/xor work, arithmetic goes through integers */
static nir_def *
binop(struct tr *t, LLVMOpcode op, nir_def *x, nir_def *y)
{
	nir_builder *b = &t->b;
	switch (op) {
	case LLVMAdd:
		return nir_iadd(b, x, y);
	case LLVMSub:
		return nir_isub(b, x, y);
	case LLVMMul:
		return nir_imul(b, x, y);
	case LLVMUDiv:
		return nir_udiv(b, x, y);
	case LLVMSDiv:
		return nir_idiv(b, x, y);
	case LLVMURem:
		return nir_umod(b, x, y);
	case LLVMSRem:
		return nir_irem(b, x, y);
	case LLVMShl:
		return nir_ishl(b, x, nir_u2u32(b, y));
	case LLVMLShr:
		return nir_ushr(b, x, nir_u2u32(b, y));
	case LLVMAShr:
		return nir_ishr(b, x, nir_u2u32(b, y));
	case LLVMAnd:
		return nir_iand(b, x, y);
	case LLVMOr:
		return nir_ior(b, x, y);
	case LLVMXor:
		return nir_ixor(b, x, y);
	case LLVMFAdd:
		return nir_fadd(b, x, y);
	case LLVMFSub:
		return nir_fsub(b, x, y);
	case LLVMFMul:
		return nir_fmul(b, x, y);
	case LLVMFDiv:
		return nir_fdiv(b, x, y);
	case LLVMFRem:
		return nir_fsub(b, x, nir_fmul(b, y, nir_ftrunc(b, nir_fdiv(b, x, y))));
	default:
		fail(t, "binary opcode %d", op);
	}
}

static struct val *
agg_copy(struct tr *t, struct val *v)
{
	if (v->kind != V_AGG) {
		return v;
	}
	struct val *c = mkval(t, V_AGG);
	c->n = v->n;
	c->e = rzalloc_array(t->s, struct val *, c->n);
	memcpy(c->e, v->e, sizeof(*c->e) * c->n);
	return c;
}

static void ret(struct tr *t, LLVMValueRef inst);

static void
instruction(struct tr *t, LLVMValueRef inst)
{
	nir_builder *b = &t->b;
	LLVMOpcode op = LLVMGetInstructionOpcode(inst);
	LLVMTypeRef ty = LLVMTypeOf(inst);
	struct val *r = NULL;
	switch (op) {
	case LLVMAdd:
	case LLVMSub:
	case LLVMMul:
	case LLVMUDiv:
	case LLVMSDiv:
	case LLVMURem:
	case LLVMSRem:
	case LLVMShl:
	case LLVMLShr:
	case LLVMAShr:
	case LLVMAnd:
	case LLVMOr:
	case LLVMXor:
	case LLVMFAdd:
	case LLVMFSub:
	case LLVMFMul:
	case LLVMFDiv:
	case LLVMFRem: {
		nir_def *x = getd(t, LLVMGetOperand(inst, 0)), *y = getd(t, LLVMGetOperand(inst, 1));
		if (x->bit_size == 1 && (op == LLVMAdd || op == LLVMSub)) {
			r = defval(t, nir_ixor(b, x, y));
		} else if (x->bit_size == 1 && op == LLVMMul) {
			r = defval(t, nir_iand(b, x, y));
		} else {
			r = defval(t, binop(t, op, x, y));
		}
		break;
	}
	case LLVMFNeg:
		r = defval(t, nir_fneg(b, getd(t, LLVMGetOperand(inst, 0))));
		break;
	case LLVMICmp:
		r = defval(t, icmp(b, LLVMGetICmpPredicate(inst), getd(t, LLVMGetOperand(inst, 0)), getd(t, LLVMGetOperand(inst, 1))));
		break;
	case LLVMFCmp:
		r = defval(t, fcmp(b, LLVMGetFCmpPredicate(inst), getd(t, LLVMGetOperand(inst, 0)), getd(t, LLVMGetOperand(inst, 1))));
		break;
	case LLVMTrunc:
	case LLVMZExt:
	case LLVMSExt: {
		nir_def *x = getd(t, LLVMGetOperand(inst, 0));
		unsigned bits = scalar_bits(t, ty);
		if (bits == 1) {
			r = defval(t, nir_ine_imm(b, nir_iand_imm(b, x, 1), 0));
		} else if (x->bit_size == 1) {
			nir_def *v = nir_b2iN(b, x, bits);
			r = defval(t, op == LLVMSExt ? nir_ineg(b, v) : v);
		} else {
			r = defval(t, op == LLVMSExt ? nir_i2iN(b, x, bits) : nir_u2uN(b, x, bits));
		}
		break;
	}
	case LLVMFPToUI:
	case LLVMFPToSI:
	case LLVMUIToFP:
	case LLVMSIToFP:
	case LLVMFPTrunc:
	case LLVMFPExt: {
		nir_def *x = getd(t, LLVMGetOperand(inst, 0));
		char sk = op == LLVMUIToFP ? 'u' : op == LLVMSIToFP ? 's' : 'f';
		char dk = op == LLVMFPToUI ? 'u' : op == LLVMFPToSI ? 's' : 'f';
		r = defval(t, conv(t, x, sk, dk, scalar_bits(t, ty)));
		break;
	}
	case LLVMBitCast:
	case LLVMAddrSpaceCast:
	case LLVMPtrToInt:
	case LLVMIntToPtr: {
		struct val *x = get(t, LLVMGetOperand(inst, 0));
		if (x->kind != V_DEF) {
			r = x;
			break;
		}
		unsigned bits = scalar_bits(t, ty), n = type_comps(ty);
		nir_def *d = x->def;
		if (d->bit_size * d->num_components == bits * n && (d->bit_size != bits || d->num_components != n)) {
			d = nir_bitcast_vector(b, d, bits);
		} else if (d->bit_size != bits && d->num_components == 1 && n == 1) {
			d = nir_u2uN(b, d, bits);
		}
		r = defval(t, d);
		break;
	}
	case LLVMSelect: {
		struct val *x = get(t, LLVMGetOperand(inst, 1)), *y = get(t, LLVMGetOperand(inst, 2));
		nir_def *c = getd(t, LLVMGetOperand(inst, 0));
		if (x->kind != V_DEF || y->kind != V_DEF) {
			fail(t, "select of non-values: %s", inst_text(inst));
		}
		if (c->num_components == 1 && x->def->num_components > 1) {
			c = broadcast(b, c, x->def->num_components);
		}
		r = defval(t, nir_bcsel(b, c, x->def, y->def));
		break;
	}
	case LLVMExtractElement: {
		nir_def *v = getd(t, LLVMGetOperand(inst, 0));
		LLVMValueRef idx = LLVMGetOperand(inst, 1);
		if (LLVMIsAConstantInt(idx)) {
			r = defval(t, nir_channel(b, v, (unsigned)LLVMConstIntGetZExtValue(idx)));
		} else {
			nir_def *i = nir_u2u32(b, getd(t, idx)), *x = nir_channel(b, v, 0);
			for (unsigned k = 1; k < v->num_components; k++) {
				x = nir_bcsel(b, nir_ieq_imm(b, i, k), nir_channel(b, v, k), x);
			}
			r = defval(t, x);
		}
		break;
	}
	case LLVMInsertElement: {
		nir_def *v = getd(t, LLVMGetOperand(inst, 0)), *e = getd(t, LLVMGetOperand(inst, 1));
		LLVMValueRef idx = LLVMGetOperand(inst, 2);
		nir_def *c[16];
		for (unsigned k = 0; k < v->num_components; k++) {
			c[k] = nir_channel(b, v, k);
			if (LLVMIsAConstantInt(idx)) {
				if (LLVMConstIntGetZExtValue(idx) == k) {
					c[k] = e;
				}
			} else {
				c[k] = nir_bcsel(b, nir_ieq_imm(b, nir_u2u32(b, getd(t, idx)), k), e, c[k]);
			}
		}
		r = defval(t, nir_vec(b, c, v->num_components));
		break;
	}
	case LLVMShuffleVector: {
		nir_def *x = getd(t, LLVMGetOperand(inst, 0)), *y = getd(t, LLVMGetOperand(inst, 1));
		unsigned n = LLVMGetNumMaskElements(inst), nx = x->num_components;
		nir_def *c[16];
		for (unsigned k = 0; k < n && k < 16; k++) {
			int m = LLVMGetMaskValue(inst, k);
			if (m < 0) {
				c[k] = nir_undef(b, 1, x->bit_size);
			} else {
				c[k] = (unsigned)m < nx ? nir_channel(b, x, m) : nir_channel(b, y, m - nx);
			}
		}
		r = defval(t, nir_vec(b, c, n));
		break;
	}
	case LLVMExtractValue: {
		struct val *v = get(t, LLVMGetOperand(inst, 0));
		const unsigned *idx = LLVMGetIndices(inst);
		for (unsigned k = 0; k < LLVMGetNumIndices(inst); k++) {
			if (v->kind != V_AGG || idx[k] >= v->n) {
				fail(t, "extractvalue: %s", inst_text(inst));
			}
			v = v->e[idx[k]];
		}
		r = v;
		break;
	}
	case LLVMInsertValue: {
		struct val *v = get(t, LLVMGetOperand(inst, 0));
		struct val *e = get(t, LLVMGetOperand(inst, 1));
		const unsigned *idx = LLVMGetIndices(inst);
		unsigned ni = LLVMGetNumIndices(inst);
		if (v->kind == V_UNDEF || v->kind == V_DEF) {
			v = constant(t, LLVMGetUndef(LLVMTypeOf(inst)));
		}
		struct val *root = agg_copy(t, v), *cur = root;
		for (unsigned k = 0; k + 1 < ni; k++) {
			cur->e[idx[k]] = agg_copy(t, cur->e[idx[k]]);
			cur = cur->e[idx[k]];
		}
		cur->e[idx[ni - 1]] = e;
		r = root;
		break;
	}
	case LLVMGetElementPtr: {
		LLVMValueRef base = LLVMGetOperand(inst, 0);
		nir_def *p = getd(t, base);
		unsigned n = LLVMGetNumOperands(inst) - 1;
		LLVMValueRef idx[16];
		for (unsigned k = 0; k < n && k < 16; k++) {
			idx[k] = LLVMGetOperand(inst, k + 1);
		}
		r = defval(t, nir_iadd(b, p, gep_offset(t, LLVMGetGEPSourceElementType(inst), idx, n, p->bit_size)));
		break;
	}
	case LLVMLoad: {
		LLVMValueRef p = LLVMGetOperand(inst, 0);
		r = load_mem(t, ty, getd(t, p), LLVMGetPointerAddressSpace(LLVMTypeOf(p)), LLVMGetAlignment(inst));
		break;
	}
	case LLVMStore: {
		LLVMValueRef v = LLVMGetOperand(inst, 0), p = LLVMGetOperand(inst, 1);
		if (LLVMIsAGlobalVariable(p)) {
			/* leftover stores to function-constant globals of the static constructor */
			break;
		}
		store_mem(t, get(t, v), LLVMTypeOf(v), getd(t, p), LLVMGetPointerAddressSpace(LLVMTypeOf(p)), LLVMGetAlignment(inst));
		break;
	}
	case LLVMCall:
		r = call(t, inst);
		break;
	case LLVMFreeze:
		r = get(t, LLVMGetOperand(inst, 0));
		break;
	case LLVMAlloca:
		fail(t, "alloca (private arrays) not supported yet: %s", inst_text(inst));
	default:
		fail(t, "instruction %s", inst_text(inst));
	}
	if (r != NULL && LLVMGetTypeKind(ty) != LLVMVoidTypeKind) {
		set(t, inst, r);
	}
}

/* ------------------------------------------------------------------------------------------------ interface */

static nir_variable *
var(struct tr *t, nir_variable_mode mode, const struct glsl_type *type, const char *name, int location)
{
	nir_variable *v = nir_variable_create(t->s, mode, type, name);
	v->data.location = location;
	v->data.driver_location = location;
	return v;
}

/* [[color(rt)]]: one variable for the output and for framebuffer fetch reads of it */
static nir_variable *
color_var(struct tr *t, int64_t rt, bool isint)
{
	nir_foreach_variable_with_modes(v, t->s, nir_var_shader_out) {
		if (v->data.location == FRAG_RESULT_DATA0 + (int)rt) {
			return v;
		}
	}
	char nm[16];
	snprintf(nm, sizeof(nm), "color%lld", (long long)rt);
	t->info->color_outputs |= 1u << rt;
	return var(t, nir_var_shader_out, glsl_vector_type(isint ? GLSL_TYPE_UINT : GLSL_TYPE_FLOAT, 4), nm,
		   FRAG_RESULT_DATA0 + (int)rt);
}

static int
varying_slot_by_name(struct tr *t, const char *name)
{
	if (t->vs == NULL) {
		return -1;
	}
	for (unsigned i = 0; i < t->vs->nvaryings; i++) {
		if (!strcmp(t->vs->varyings[i].name, name)) {
			return (int)t->vs->varyings[i].slot;
		}
	}
	return -1;
}

/* the entry's arguments: builtins become system values, inputs load from variables */
static void
arguments(struct tr *t, LLVMValueRef infos)
{
	nir_builder *b = &t->b;
	unsigned n = md_n(infos);
	unsigned nparams = LLVMCountParams(t->fn);
	for (unsigned i = 0; i < n; i++) {
		LLVMValueRef in = md_op(infos, i);
		int64_t ai;
		if (!md_int(md_op(in, 0), &ai) || ai < 0 || (unsigned)ai >= nparams) {
			continue;
		}
		LLVMValueRef p = LLVMGetParam(t->fn, (unsigned)ai);
		LLVMTypeRef ty = LLVMTypeOf(p);
		bool on = pred_on(in);
		/* the kind: the first string operand that is not air.function_constant */
		int ki = md_find(in, "air.function_constant") == 1 ? 3 : 1;
		unsigned kl = 0;
		const char *kind = md_str(md_op(in, (unsigned)ki), &kl);
		char k[64];
		snprintf(k, sizeof(k), "%.*s", kind ? (int)kl : 0, kind ? kind : "");
		int64_t loc = md_key_int(in, "air.location_index", -1);
		struct val *v = NULL;
		if (!on) {
			v = mkval(t, V_UNDEF);
		} else if (!strcmp(k, "air.buffer")) {
			if (loc < 0 || loc >= SWEETMTL_MAX_BUFFERS) {
				fail(t, "buffer index %lld", (long long)loc);
			}
			t->info->buffers |= 1u << loc;
			v = defval(t, cb0_addr(t, (unsigned)loc * 8));
		} else if (!strcmp(k, "air.texture")) {
			v = mkval(t, V_TEX);
			v->binding = (int)loc;
		} else if (!strcmp(k, "air.sampler")) {
			v = mkval(t, V_SMP);
			v->binding = (int)loc;
		} else if (!strcmp(k, "air.vertex_input")) {
			if (loc < 0 || loc >= 32) {
				fail(t, "vertex input %lld", (long long)loc);
			}
			t->info->vertex_inputs |= 1u << loc;
			unsigned nc = type_comps(ty), bits = scalar_bits(t, ty);
			const struct glsl_type *gt = is_fp(ty) ? glsl_vector_type(GLSL_TYPE_FLOAT, nc)
						 : glsl_vector_type(GLSL_TYPE_UINT, nc);
			char nm[32];
			snprintf(nm, sizeof(nm), "attr%lld", (long long)loc);
			nir_variable *iv = var(t, nir_var_shader_in, gt, nm, VERT_ATTRIB_GENERIC0 + (int)loc);
			nir_def *d = nir_load_var(b, iv);
			d = is_fp(ty) ? nir_f2fN(b, d, bits) : bits == 1 ? nir_ine_imm(b, d, 0) : nir_u2uN(b, d, bits);
			v = defval(t, d);
		} else if (!strcmp(k, "air.vertex_id")) {
			t->info->uses_vertex_id = true;
			v = defval(t, nir_u2uN(b, nir_load_vertex_id(b), scalar_bits(t, ty)));
		} else if (!strcmp(k, "air.instance_id")) {
			t->info->uses_instance_id = true;
			/* Metal adds the base instance; draws here start at instance 0 */
			v = defval(t, nir_u2uN(b, nir_load_instance_id(b), scalar_bits(t, ty)));
		} else if (!strcmp(k, "air.base_instance")) {
			v = defval(t, nir_u2uN(b, nir_load_base_instance(b), scalar_bits(t, ty)));
		} else if (!strcmp(k, "air.base_vertex")) {
			v = defval(t, nir_u2uN(b, nir_load_first_vertex(b), scalar_bits(t, ty)));
		} else if (!strcmp(k, "air.position") && t->stage == MESA_SHADER_FRAGMENT) {
			v = defval(t, nir_f2fN(b, nir_trim_vector(b, nir_load_frag_coord(b), type_comps(ty)), scalar_bits(t, ty)));
		} else if (!strcmp(k, "air.front_facing")) {
			nir_def *f = nir_load_front_face(b, 1);
			v = defval(t, scalar_bits(t, ty) == 1 ? f : nir_b2iN(b, f, scalar_bits(t, ty)));
		} else if (!strcmp(k, "air.point_coord")) {
			v = defval(t, nir_f2fN(b, nir_load_point_coord(b), scalar_bits(t, ty)));
		} else if (!strcmp(k, "air.sample_id")) {
			v = defval(t, nir_u2uN(b, nir_load_sample_id(b), scalar_bits(t, ty)));
		} else if (!strcmp(k, "air.fragment_input")) {
			unsigned nl = 0;
			const char *nm = md_str(md_op(in, (unsigned)ki + 1), &nl);
			char name[96];
			snprintf(name, sizeof(name), "%.*s", nm ? (int)nl : 0, nm ? nm : "");
			int slot = varying_slot_by_name(t, name);
			if (slot < 0) {
				/* the vertex function does not write it: undefined, as on Apple GPUs */
				v = mkval(t, V_UNDEF);
			} else {
				unsigned nc = type_comps(ty);
				nir_variable *iv = var(t, nir_var_shader_in, glsl_vector_type(GLSL_TYPE_FLOAT, nc), name, slot);
				if (!is_fp(ty)) {
					iv->type = glsl_vector_type(GLSL_TYPE_UINT, nc);
				}
				iv->data.interpolation = md_find(in, "air.flat") >= 0 || !is_fp(ty) ? INTERP_MODE_FLAT
							 : md_find(in, "air.no_perspective") >= 0 ? INTERP_MODE_NOPERSPECTIVE
												 : INTERP_MODE_SMOOTH;
				iv->data.centroid = md_find(in, "air.centroid") >= 0;
				iv->data.sample = md_find(in, "air.sample") >= 0;
				nir_def *d = nir_load_var(b, iv);
				v = defval(t, is_fp(ty) ? nir_f2fN(b, d, scalar_bits(t, ty)) : nir_u2uN(b, d, scalar_bits(t, ty)));
			}
		} else if (!strcmp(k, "air.render_target") && t->stage == MESA_SHADER_FRAGMENT) {
			/* framebuffer fetch: the color attachment's current value (Metal: coherent per pixel) */
			int64_t rt = 0;
			md_int(md_op(in, (unsigned)ki + 1), &rt);
			if (rt < 0 || rt > 7) {
				fail(t, "framebuffer fetch of color %lld", (long long)rt);
			}
			nir_variable *cv = color_var(t, rt, !is_fp(ty));
			cv->data.fb_fetch_output = true;
			cv->data.access |= ACCESS_COHERENT;
			t->s->info.fs.uses_fbfetch_output = true;
			nir_def *d = nir_trim_vector(b, nir_load_var(b, cv), type_comps(ty));
			v = defval(t, is_fp(ty) ? nir_f2fN(b, d, scalar_bits(t, ty)) : nir_u2uN(b, d, scalar_bits(t, ty)));
		} else if (!strcmp(k, "air.thread_position_in_grid")) {
			v = defval(t, nir_u2uN(b, nir_trim_vector(b, nir_load_global_invocation_id(b, 32), type_comps(ty)), scalar_bits(t, ty)));
		} else if (!strcmp(k, "air.thread_position_in_threadgroup")) {
			v = defval(t, nir_u2uN(b, nir_trim_vector(b, nir_load_local_invocation_id(b), type_comps(ty)), scalar_bits(t, ty)));
		} else if (!strcmp(k, "air.threadgroup_position_in_grid")) {
			v = defval(t, nir_u2uN(b, nir_trim_vector(b, nir_load_workgroup_id(b), type_comps(ty)), scalar_bits(t, ty)));
		} else {
			fail(t, "argument %lld: %s", (long long)ai, k);
		}
		set(t, p, v);
	}
	/* arguments without metadata (unused) */
	for (unsigned i = 0; i < nparams; i++) {
		LLVMValueRef p = LLVMGetParam(t->fn, i);
		if (!_mesa_hash_table_search(t->vals, p)) {
			set(t, p, mkval(t, V_UNDEF));
		}
	}
}

/* the entry's outputs: the vertex function's return struct, the fragment function's colors */
static void
outputs(struct tr *t, LLVMValueRef infos)
{
	unsigned n = md_n(infos);
	t->nouts = 0;
	for (unsigned i = 0; i < n && i < 48; i++) {
		LLVMValueRef o = md_op(infos, i);
		struct out *out = &t->outs[t->nouts++];
		memset(out, 0, sizeof(*out));
		bool on = pred_on(o);
		int ki = md_find(o, "air.function_constant") == 0 ? 2 : 0;
		unsigned kl = 0;
		const char *kind = md_str(md_op(o, (unsigned)ki), &kl);
		char k[64];
		snprintf(k, sizeof(k), "%.*s", kind ? (int)kl : 0, kind ? kind : "");
		char tn[32];
		md_key_str(o, "air.arg_type_name", tn, sizeof(tn));
		unsigned comps = 1;
		size_t tl = strlen(tn);
		if (tl > 0 && tn[tl - 1] >= '2' && tn[tl - 1] <= '4') {
			comps = (unsigned)(tn[tl - 1] - '0');
		}
		out->comps = comps;
		bool isint = strncmp(tn, "int", 3) == 0 || strncmp(tn, "uint", 4) == 0 || strncmp(tn, "short", 5) == 0 ||
			     strncmp(tn, "ushort", 6) == 0 || strncmp(tn, "char", 4) == 0 || strncmp(tn, "uchar", 5) == 0 ||
			     strncmp(tn, "bool", 4) == 0;
		const struct glsl_type *gt = glsl_vector_type(isint ? GLSL_TYPE_UINT : GLSL_TYPE_FLOAT, comps);
		if (!on) {
			continue;
		}
		if (!strcmp(k, "air.position")) {
			out->what = 1;
			out->var = var(t, nir_var_shader_out, glsl_vec4_type(), "position", VARYING_SLOT_POS);
		} else if (!strcmp(k, "air.vertex_output")) {
			unsigned nl = 0;
			const char *nm = md_str(md_op(o, (unsigned)ki + 1), &nl);
			struct sweetmtl_shader_info *inf = t->info;
			if (inf->nvaryings >= SWEETMTL_MAX_VARYINGS) {
				fail(t, "more than %d varyings", SWEETMTL_MAX_VARYINGS);
			}
			struct sweetmtl_varying *vy = &inf->varyings[inf->nvaryings];
			snprintf(vy->name, sizeof(vy->name), "%.*s", nm ? (int)nl : 0, nm ? nm : "");
			vy->slot = VARYING_SLOT_VAR0 + inf->nvaryings;
			vy->components = comps;
			inf->nvaryings++;
			out->what = 2;
			out->var = var(t, nir_var_shader_out, gt, vy->name, (int)vy->slot);
		} else if (!strcmp(k, "air.point_size")) {
			out->what = 3;
			out->var = var(t, nir_var_shader_out, glsl_float_type(), "psiz", VARYING_SLOT_PSIZ);
		} else if (!strcmp(k, "air.render_target")) {
			int64_t rt = 0;
			md_int(md_op(o, (unsigned)ki + 1), &rt);
			out->what = 4;
			out->comps = 4;
			out->var = color_var(t, rt, isint);
		} else if (!strcmp(k, "air.depth")) {
			out->what = 5;
			out->var = var(t, nir_var_shader_out, glsl_float_type(), "depth", FRAG_RESULT_DEPTH);
			t->info->writes_depth = true;
		} else if (!strcmp(k, "air.clip_distance")) {
			out->what = 6; /* not used by the map's first shaders: dropped for now */
		} else {
			fail(t, "output %s", k);
		}
	}
}

static void
store_out(struct tr *t, struct out *o, struct val *v)
{
	nir_builder *b = &t->b;
	if (o->var == NULL || v == NULL || v->kind != V_DEF) {
		return;
	}
	nir_def *d = v->def;
	bool isint = glsl_get_base_type(glsl_without_array(o->var->type)) == GLSL_TYPE_UINT;
	d = d->bit_size == 1 ? nir_b2iN(b, d, 32) : isint ? nir_u2u32(b, d) : nir_f2f32(b, d);
	unsigned nc = glsl_get_vector_elements(o->var->type);
	if (d->num_components > nc) {
		d = nir_trim_vector(b, d, nc);
	} else if (d->num_components < nc) {
		d = nir_pad_vector_imm_int(b, d, o->what == 4 ? 0 : 0, nc);
		if (o->what == 4 && v->def->num_components < 4 && !isint) {
			/* a color with fewer than 4 components: alpha 1 */
			d = nir_vector_insert_imm(b, d, nir_imm_float(b, 1.0f), 3);
		}
	}
	nir_store_var(b, o->var, d, nir_component_mask(nc));
}

static void
ret(struct tr *t, LLVMValueRef inst)
{
	if (LLVMGetNumOperands(inst) == 0) {
		return;
	}
	struct val *v = get(t, LLVMGetOperand(inst, 0));
	if (t->nouts == 1 && v->kind == V_DEF) {
		store_out(t, &t->outs[0], v);
		return;
	}
	if (v->kind != V_AGG) {
		if (v->kind == V_UNDEF) {
			return;
		}
		fail(t, "return value is not the output struct: %s", inst_text(inst));
	}
	for (unsigned i = 0; i < t->nouts && i < v->n; i++) {
		store_out(t, &t->outs[i], v->e[i]);
	}
}

/* ------------------------------------------------------------------------------------------------ control flow */

static nir_block *
nblock(struct tr *t, LLVMBasicBlockRef bb)
{
	struct hash_entry *he = _mesa_hash_table_search(t->blocks, bb);
	if (he) {
		return he->data;
	}
	nir_block *nb = nir_block_create(t->s);
	exec_list_push_tail(&t->impl->body, &nb->cf_node.node);
	nb->cf_node.parent = &t->impl->cf_node;
	_mesa_hash_table_insert(t->blocks, bb, nb);
	return nb;
}

static void
order_dfs(LLVMBasicBlockRef bb, struct set *seen, LLVMBasicBlockRef *post, unsigned *n)
{
	if (_mesa_set_search(seen, bb)) {
		return;
	}
	_mesa_set_add(seen, bb);
	LLVMValueRef term = LLVMGetBasicBlockTerminator(bb);
	unsigned ns = term ? LLVMGetNumSuccessors(term) : 0;
	for (unsigned i = 0; i < ns; i++) {
		order_dfs(LLVMGetSuccessor(term, i), seen, post, n);
	}
	post[(*n)++] = bb;
}

static void
body(struct tr *t)
{
	nir_builder *b = &t->b;
	unsigned nbb = LLVMCountBasicBlocks(t->fn);
	LLVMBasicBlockRef *post = calloc(nbb, sizeof(*post));
	struct set *seen = _mesa_pointer_set_create(NULL);
	unsigned n = 0;
	order_dfs(LLVMGetEntryBasicBlock(t->fn), seen, post, &n);
	_mesa_set_destroy(seen, NULL);
	_mesa_hash_table_insert(t->blocks, LLVMGetEntryBasicBlock(t->fn), nir_start_block(t->impl));
	for (int k = (int)n - 1; k >= 0; k--) {
		LLVMBasicBlockRef bb = post[k];
		nir_block *nb = nblock(t, bb);
		b->cursor = nir_after_block(nb);
		LLVMValueRef inst;
		/* phis first: their variables, stored at the end of each predecessor (later) */
		for (inst = LLVMGetFirstInstruction(bb); inst && LLVMGetInstructionOpcode(inst) == LLVMPHI;
		     inst = LLVMGetNextInstruction(inst)) {
			LLVMTypeRef ty = LLVMTypeOf(inst);
			if (is_agg(ty)) {
				fail(t, "phi of an aggregate: %s", inst_text(inst));
			}
			nir_variable *pv = nir_local_variable_create(t->impl, glsl_of(t, ty), "phi");
			if (t->nphis == t->capphis) {
				t->capphis = MAX2(32, t->capphis * 2);
				t->phis = realloc(t->phis, sizeof(*t->phis) * t->capphis);
			}
			t->phis[t->nphis++] = (struct phi){inst, pv};
			set(t, inst, defval(t, nir_load_var(b, pv)));
		}
		for (; inst; inst = LLVMGetNextInstruction(inst)) {
			LLVMOpcode op = LLVMGetInstructionOpcode(inst);
			if (op == LLVMBr || op == LLVMSwitch || op == LLVMRet || op == LLVMUnreachable) {
				break;
			}
			instruction(t, inst);
		}
		nir_instr *end = &nir_nop(b)->instr;
		_mesa_hash_table_insert(t->ends, bb, end);
		if (inst == NULL) {
			fail(t, "block without terminator");
		}
		switch (LLVMGetInstructionOpcode(inst)) {
		case LLVMBr:
			if (LLVMIsConditional(inst)) {
				nir_def *c = getd(t, LLVMGetCondition(inst));
				nir_block *tb = nblock(t, LLVMGetSuccessor(inst, 0)), *eb = nblock(t, LLVMGetSuccessor(inst, 1));
				if (tb == eb) {
					nir_goto(b, tb);
				} else {
					nir_goto_if(b, tb, c, eb);
				}
			} else {
				nir_goto(b, nblock(t, LLVMGetSuccessor(inst, 0)));
			}
			break;
		case LLVMSwitch: {
			nir_def *sel = getd(t, LLVMGetOperand(inst, 0));
			unsigned ncase = LLVMGetNumSuccessors(inst);
			for (unsigned c = 1; c < ncase; c++) {
				LLVMValueRef cv = LLVMGetOperand(inst, 2 * c);
				nir_def *cond = nir_ieq_imm(b, sel, (int64_t)LLVMConstIntGetZExtValue(cv));
				nir_block *next = nir_block_create(t->s);
				exec_list_push_tail(&t->impl->body, &next->cf_node.node);
				next->cf_node.parent = &t->impl->cf_node;
				nir_goto_if(b, nblock(t, LLVMGetSuccessor(inst, c)), cond, next);
				b->cursor = nir_after_block(next);
			}
			nir_goto(b, nblock(t, LLVMGetSwitchDefaultDest(inst)));
			break;
		}
		case LLVMRet:
			ret(t, inst);
			nir_goto(b, t->impl->end_block);
			break;
		default:
			nir_goto(b, t->impl->end_block);
			break;
		}
	}
	/* blocks never reached from the entry: still need a jump out */
	hash_table_foreach(t->blocks, he) {
		nir_block *nb = he->data;
		if (nb != nir_start_block(t->impl) && nir_block_last_instr(nb) == NULL) {
			b->cursor = nir_after_block(nb);
			nir_goto(b, t->impl->end_block);
		}
	}
	/* phi values: stored before each predecessor's jump */
	for (unsigned i = 0; i < t->nphis; i++) {
		LLVMValueRef phi = t->phis[i].inst;
		unsigned ni = LLVMCountIncoming(phi);
		for (unsigned j = 0; j < ni; j++) {
			LLVMBasicBlockRef pb = LLVMGetIncomingBlock(phi, j);
			struct hash_entry *he = _mesa_hash_table_search(t->ends, pb);
			if (he == NULL) {
				continue; /* an unreachable predecessor */
			}
			b->cursor = nir_before_instr(he->data);
			struct val *v = get(t, LLVMGetIncomingValue(phi, j));
			nir_def *d = v->kind == V_DEF ? v->def : nir_undef(b, type_comps(LLVMTypeOf(phi)), scalar_bits(t, LLVMTypeOf(phi)));
			nir_store_var(b, t->phis[i].var, d, nir_component_mask(d->num_components));
		}
	}
	free(post);
}

/* ------------------------------------------------------------------------------------------------ LLVM side */

static const char *
stage_md(int stage)
{
	return stage == MESA_SHADER_VERTEX ? "air.vertex" : stage == MESA_SHADER_FRAGMENT ? "air.fragment" : "air.kernel";
}

/* the !air.vertex/fragment/kernel node of `name` and its stage */
static LLVMValueRef
find_entry(LLVMModuleRef mod, const char *name, int *stage)
{
	static const int stages[] = {MESA_SHADER_VERTEX, MESA_SHADER_FRAGMENT, MESA_SHADER_COMPUTE};
	for (unsigned s = 0; s < 3; s++) {
		const char *md = stage_md(stages[s]);
		unsigned n = LLVMGetNamedMetadataNumOperands(mod, md);
		if (n == 0) {
			continue;
		}
		LLVMValueRef *ops = calloc(n, sizeof(*ops));
		LLVMGetNamedMetadataOperands(mod, md, ops);
		for (unsigned i = 0; i < n; i++) {
			LLVMValueRef f = md_op(ops[i], 0);
			if (f && (name == NULL || !strcmp(vname(f), name))) {
				LLVMValueRef node = ops[i];
				free(ops);
				*stage = stages[s];
				return node;
			}
		}
		free(ops);
	}
	return NULL;
}

/* function constants: values into their initializer globals; false when a required one is missing */
static void
specialize(struct tr *t, sweetmtl_fc_lookup fc, void *user)
{
	unsigned n = LLVMGetNamedMetadataNumOperands(t->mod, "air.function_constants");
	LLVMValueRef *ops = n ? calloc(n, sizeof(*ops)) : NULL;
	if (n) {
		LLVMGetNamedMetadataOperands(t->mod, "air.function_constants", ops);
	}
	for (unsigned i = 0; i < n; i++) {
		LLVMValueRef node = ops[i];
		LLVMValueRef gv = md_op(node, 0);
		char type[32], name[128];
		unsigned l = 0;
		const char *s = md_str(md_op(node, 1), &l);
		snprintf(type, sizeof(type), "%.*s", s ? (int)l : 0, s ? s : "");
		s = md_str(md_op(node, 2), &l);
		snprintf(name, sizeof(name), "%.*s", s ? (int)l : 0, s ? s : "");
		int64_t index = -1;
		md_int(md_op(node, 3), &index);
		if (gv == NULL || !LLVMIsAGlobalVariable(gv)) {
			continue;
		}
		LLVMTypeRef ty = LLVMGlobalGetValueType(gv);
		uint8_t value[16] = {0};
		bool have = fc && fc(user, name, (unsigned)(index < 0 ? 0 : index), type, value, sizeof(value));
		LLVMValueRef c;
		switch (LLVMGetTypeKind(ty)) {
		case LLVMIntegerTypeKind: {
			uint64_t x = 0;
			memcpy(&x, value, (LLVMGetIntTypeWidth(ty) + 7) / 8);
			if (!strcmp(type, "bool")) {
				x = value[0] != 0;
			}
			c = LLVMConstInt(ty, x, 0);
			break;
		}
		case LLVMFloatTypeKind: {
			float f;
			memcpy(&f, value, 4);
			c = LLVMConstReal(ty, f);
			break;
		}
		case LLVMHalfTypeKind: {
			uint16_t h;
			memcpy(&h, value, 2);
			c = LLVMConstReal(ty, _mesa_half_to_float(h));
			break;
		}
		default:
			c = LLVMConstNull(ty);
			if (have) {
				/* vectors: element by element */
				if (LLVMGetTypeKind(ty) == LLVMVectorTypeKind) {
					LLVMTypeRef et = LLVMGetElementType(ty);
					unsigned vn = LLVMGetVectorSize(ty), es = (unsigned)LLVMABISizeOfType(t->td, et);
					LLVMValueRef el[16];
					for (unsigned k = 0; k < vn && k < 16; k++) {
						if (LLVMGetTypeKind(et) == LLVMFloatTypeKind) {
							float f;
							memcpy(&f, value + k * es, 4);
							el[k] = LLVMConstReal(et, f);
						} else if (LLVMGetTypeKind(et) == LLVMHalfTypeKind) {
							uint16_t h;
							memcpy(&h, value + k * es, 2);
							el[k] = LLVMConstReal(et, _mesa_half_to_float(h));
						} else {
							uint64_t x = 0;
							memcpy(&x, value + k * es, es);
							el[k] = LLVMConstInt(et, x, 0);
						}
					}
					c = LLVMConstVector(el, vn);
				}
			}
			break;
		}
		LLVMSetInitializer(gv, c);
		LLVMSetExternallyInitialized(gv, 0);
		LLVMSetGlobalConstant(gv, 1);
	}
	free(ops);
	/* air.normalize_function_constant_predicate(x) = x != 0, so globalopt can run the static constructor */
	LLVMValueRef norm = LLVMGetNamedFunction(t->mod, "air.normalize_function_constant_predicate.i8");
	if (norm) {
		LLVMBuilderRef bld = LLVMCreateBuilderInContext(t->lctx);
		for (LLVMUseRef u = LLVMGetFirstUse(norm); u;) {
			LLVMValueRef ci = LLVMGetUser(u);
			u = LLVMGetNextUse(u);
			if (LLVMGetInstructionOpcode(ci) != LLVMCall) {
				continue;
			}
			LLVMPositionBuilderBefore(bld, ci);
			LLVMValueRef x = LLVMGetOperand(ci, 0);
			LLVMValueRef ne = LLVMBuildICmp(bld, LLVMIntNE, x, LLVMConstNull(LLVMTypeOf(x)), "");
			LLVMValueRef r = LLVMBuildZExt(bld, ne, LLVMTypeOf(ci), "");
			LLVMReplaceAllUsesWith(ci, r);
			LLVMInstructionEraseFromParent(ci);
		}
		LLVMDisposeBuilder(bld);
	}
}

static bool
optimize(struct tr *t, LLVMValueRef entry)
{
	/* everything but the entry is internal, so it is inlined and dropped */
	for (LLVMValueRef f = LLVMGetFirstFunction(t->mod); f; f = LLVMGetNextFunction(f)) {
		if (f != entry && !LLVMIsDeclaration(f)) {
			LLVMSetLinkage(f, LLVMInternalLinkage);
			LLVMRemoveEnumAttributeAtIndex(f, LLVMAttributeFunctionIndex, LLVMGetEnumAttributeKindForName("noinline", 8));
			LLVMAddAttributeAtIndex(f, LLVMAttributeFunctionIndex,
						LLVMCreateEnumAttribute(t->lctx, LLVMGetEnumAttributeKindForName("alwaysinline", 12), 0));
		}
	}
	LLVMPassBuilderOptionsRef o = LLVMCreatePassBuilderOptions();
	LLVMErrorRef e = LLVMRunPasses(t->mod,
				       "globalopt,ipsccp,always-inline,function(sroa,early-cse,instcombine,simplifycfg),"
				       "globalopt,function(sroa,instcombine,gvn,simplifycfg,adce,instcombine),globaldce",
				       NULL, o);
	LLVMDisposePassBuilderOptions(o);
	if (e) {
		char *m = LLVMGetErrorMessage(e);
		snprintf(t->err, t->errsize, "LLVM passes: %s", m);
		LLVMDisposeErrorMessage(m);
		return false;
	}
	return true;
}

/* ------------------------------------------------------------------------------------------------ entry */

struct nir_shader *
sweetmtl_air_to_nir(const void *bitcode, size_t size, const char *name, sweetmtl_fc_lookup fc, void *fc_user,
		    const struct sweetmtl_shader_info *vs, const struct nir_shader_compiler_options *options,
		    struct sweetmtl_shader_info *info, char *err, size_t errsize)
{
	struct tr tt;
	struct tr *volatile t = &tt;
	memset(&tt, 0, sizeof(tt));
	memset(info, 0, sizeof(*info));
	t->err = err;
	t->errsize = errsize;
	t->info = info;
	t->vs = vs;
	err[0] = '\0';
	snprintf(info->entry, sizeof(info->entry), "%s", name ? name : "");

	t->lctx = LLVMContextCreate();
	LLVMMemoryBufferRef mb = LLVMCreateMemoryBufferWithMemoryRangeCopy(bitcode, size, "air");
	if (LLVMParseBitcodeInContext2(t->lctx, mb, &t->mod)) {
		snprintf(err, errsize, "bitcode could not be read");
		LLVMDisposeMemoryBuffer(mb);
		LLVMContextDispose(t->lctx);
		return NULL;
	}
	LLVMDisposeMemoryBuffer(mb);
	/* AIR's triple (air64-apple-ios) has no LLVM target: passes run target-independent */
	LLVMSetTarget(t->mod, "");
	t->td = LLVMGetModuleDataLayout(t->mod);

	nir_shader *volatile s = NULL;
	if (setjmp(t->fail)) {
		if (s) {
			ralloc_free(s);
		}
		if (t->globals) {
			_mesa_hash_table_destroy(t->globals, NULL);
		}
		free(t->cdata);
		free(t->phis);
		LLVMDisposeModule(t->mod);
		LLVMContextDispose(t->lctx);
		return NULL;
	}
	int stage = -1;
	LLVMValueRef node = find_entry(t->mod, name, &stage);
	if (node == NULL) {
		fail(t, "no Metal entry point %s in the bitcode", name ? name : "(any)");
	}
	t->fn = md_op(node, 0);
	t->stage = stage;
	info->stage = stage;
	specialize(t, fc, fc_user);
	if (!optimize(t, t->fn)) {
		longjmp(t->fail, 1);
	}
	/* metadata after the passes: the predicate globals now hold their values */
	node = find_entry(t->mod, name, &stage);
	t->fn = md_op(node, 0);

	s = nir_shader_create(NULL, stage, options);
	t->s = s;
	s->info.name = ralloc_strdup(s, name ? name : "metal");
	s->info.separate_shader = true;
	s->info.num_ubos = 1;
	t->vals = _mesa_pointer_hash_table_create(s);
	t->blocks = _mesa_pointer_hash_table_create(s);
	t->ends = _mesa_pointer_hash_table_create(s);
	t->globals = _mesa_pointer_hash_table_create(NULL);

	/* constexpr samplers */
	unsigned nss = LLVMGetNamedMetadataNumOperands(t->mod, "air.sampler_states");
	if (nss) {
		LLVMValueRef *ops = calloc(nss, sizeof(*ops));
		LLVMGetNamedMetadataOperands(t->mod, "air.sampler_states", ops);
		for (unsigned i = 0; i < nss && info->nconst_samplers < 8; i++) {
			LLVMValueRef gv = md_op(ops[i], 1);
			if (gv && LLVMIsAGlobalVariable(gv) && LLVMGetInitializer(gv) && LLVMIsAConstantInt(LLVMGetInitializer(gv))) {
				t->csamp[info->nconst_samplers] = gv;
				info->const_sampler[info->nconst_samplers] = LLVMConstIntGetZExtValue(LLVMGetInitializer(gv));
				info->samplers |= 1u << (SWEETMTL_CONST_SAMPLER_BASE + info->nconst_samplers);
				info->nconst_samplers++;
			}
		}
		free(ops);
	}

	nir_function *f = nir_function_create(s, "main");
	f->is_entrypoint = true;
	t->impl = nir_function_impl_create(f);
	t->impl->structured = false;
	t->b = nir_builder_at(nir_after_impl(t->impl));
	if (stage == MESA_SHADER_COMPUTE) {
		s->info.workgroup_size_variable = true;
	}

	/* !air.vertex = !{ptr @f, !outputs, !inputs}; !air.fragment likewise; !air.kernel = !{ptr @f, !{}, !inputs} */
	LLVMValueRef outs = md_op(node, 1), ins = md_op(node, 2);
	outputs(t, outs);
	arguments(t, ins);
	body(t);

	nir_lower_goto_ifs(s);
	nir_validate_shader(s, "after nir_lower_goto_ifs");
	NIR_PASS(_, s, nir_lower_vars_to_ssa);
	NIR_PASS(_, s, nir_opt_dce);
	NIR_PASS(_, s, nir_lower_global_vars_to_local);
	NIR_PASS(_, s, nir_remove_dead_variables, nir_var_function_temp, NULL);
	nir_shader_gather_info(s, nir_shader_get_entrypoint(s));

	if (t->csize > 0) {
		info->constdata = t->cdata;
		info->constdata_size = t->csize;
		t->cdata = NULL;
	}
	_mesa_hash_table_destroy(t->globals, NULL);
	free(t->cdata);
	free(t->phis);
	LLVMDisposeModule(t->mod);
	LLVMContextDispose(t->lctx);
	return s;
}
