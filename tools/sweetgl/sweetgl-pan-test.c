/*
 * sweetgl-pan-test: Mesa panfrost (GLES 3.1) on the Mali-G610 through the SweetMali service, without EAGL, with the
 * log on stderr (and SWEET_PANTHOR_DEBUG=1 unless set: every bo, bind, submit and wait). Each step reads its
 * result back and says OK or WRONG:
 *   1. clears only (no draw, no tiler): a 64x64 texture (twice) and a 64x64 renderbuffer
 *   2. compute: a shader writes 7 + 3i into a buffer (shader cores, GPU writes, CPU reads)
 *   3. compute: out[i] = in[i] + 1 for a buffer the CPU filled (CPU writes reach the GPU)
 *   4. a triangle made from gl_VertexID, no vertex buffer (vertex shading, tiler, fragment shading)
 *   5. the same triangle from a vertex buffer the CPU filled
 *   6. sweetgl_selftest(): the 256x256 version of 5
 *   7. IOSurfaces (as CoreAnimation uses them, xnu 0327): the GPU draws the triangle into a BGRA surface, read by
 *      the CPU; a surface the CPU filled is drawn as a texture and read back
 *
 *   sweetgl-pan-test [PAN_MESA_DEBUG flags, e.g. "sync,trace", or "-"] [steps, e.g. "4" or "146"; default all]
 *   SWEET_PANTHOR_FLUSHALL=1 sweetgl-pan-test: every bo is pushed out of the CPU caches before each submit
 *   SWEET_PANTHOR_DUMP=1 sweetgl-pan-test: after each job, the tiler heap and geometry buffer as the GPU sees them
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GLES3/gl31.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOSurface/IOSurfaceRef.h>

#include "sweetgl.h"

static uint8_t px[64 * 64 * 4];

/* the read-back pixels against r,g,b,a: how many match, are zero, are other; the first other */
static int
check(const char *what, int r, int g, int b, int a, GLenum err)
{
	int match = 0, zero = 0, other = 0, first = -1;
	for (int i = 0; i < 64 * 64; i++) {
		const uint8_t *p = &px[i * 4];
		if (p[0] == r && p[1] == g && p[2] == b && p[3] == a) {
			match++;
		} else if ((p[0] | p[1] | p[2] | p[3]) == 0) {
			zero++;
		} else {
			other++;
			if (first < 0) {
				first = i;
			}
		}
	}
	fprintf(stderr, "sweetgl-pan-test: %s: err %#x: %d of 4096 pixels right, %d zero, %d other", what, err, match,
	    zero, other);
	if (first >= 0) {
		fprintf(stderr, " (first other at %d,%d: %02x%02x%02x%02x)", first % 64, first / 64, px[first * 4],
		    px[first * 4 + 1], px[first * 4 + 2], px[first * 4 + 3]);
	}
	fprintf(stderr, " -> %s\n", match == 4096 ? "OK" : "WRONG");
	return match == 4096;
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
		char log[512] = "";
		glGetShaderInfoLog(s, sizeof(log), NULL, log);
		fprintf(stderr, "sweetgl-pan-test: shader compile failed: %s\n", log);
	}
	return s;
}

static GLuint
program(const char *vs, const char *fs, const char *cs)
{
	GLuint p = glCreateProgram();
	if (cs != NULL) {
		glAttachShader(p, shader(GL_COMPUTE_SHADER, cs));
	} else {
		glAttachShader(p, shader(GL_VERTEX_SHADER, vs));
		glAttachShader(p, shader(GL_FRAGMENT_SHADER, fs));
	}
	glLinkProgram(p);
	GLint ok = 0;
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[512] = "";
		glGetProgramInfoLog(p, sizeof(log), NULL, log);
		fprintf(stderr, "sweetgl-pan-test: link failed: %s\n", log);
	}
	return p;
}

static GLuint
color_fbo(int renderbuffer)
{
	GLuint fbo, obj;
	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	if (renderbuffer) {
		glGenRenderbuffers(1, &obj);
		glBindRenderbuffer(GL_RENDERBUFFER, obj);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 64, 64);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, obj);
	} else {
		glGenTextures(1, &obj);
		glBindTexture(GL_TEXTURE_2D, obj);
		glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 64, 64);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, obj, 0);
	}
	GLenum fbs = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	if (fbs != GL_FRAMEBUFFER_COMPLETE) {
		fprintf(stderr, "sweetgl-pan-test: framebuffer status %#x\n", fbs);
	}
	glViewport(0, 0, 64, 64);
	return fbo;
}

static void
read_back(void)
{
	memset(px, 0x55, sizeof(px));
	glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, px);
}

static int
clear_tests(void)
{
	int ok = 1;
	color_fbo(0);
	glClearColor(0, 1, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	read_back();
	ok &= check("1a texture cleared green", 0, 255, 0, 255, glGetError());

	glClearColor(1, 1, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	glFinish();
	read_back();
	ok &= check("1b texture cleared yellow, glFinish first", 255, 255, 0, 255, glGetError());

	color_fbo(1);
	glClearColor(1, 0, 1, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	read_back();
	ok &= check("1c renderbuffer cleared magenta", 255, 0, 255, 255, glGetError());
	return ok;
}

static int
compute_tests(void)
{
	static const char *cs_write =
	    "#version 310 es\nlayout(local_size_x = 64) in;\n"
	    "layout(std430, binding = 0) buffer O { uint o[]; };\n"
	    "void main() { o[gl_GlobalInvocationID.x] = 7u + 3u * gl_GlobalInvocationID.x; }\n";
	static const char *cs_add =
	    "#version 310 es\nlayout(local_size_x = 64) in;\n"
	    "layout(std430, binding = 0) buffer O { uint o[]; };\n"
	    "layout(std430, binding = 1) readonly buffer I { uint i[]; };\n"
	    "void main() { o[gl_GlobalInvocationID.x] = i[gl_GlobalInvocationID.x] + 1u; }\n";
	int ok = 1;
	uint32_t data[256];
	GLuint buf[2];
	glGenBuffers(2, buf);

	for (int step = 0; step < 2; step++) {
		GLuint p = program(NULL, NULL, step == 0 ? cs_write : cs_add);
		glUseProgram(p);
		for (int i = 0; i < 256; i++) {
			data[i] = 0xdeadbeefu;
		}
		glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf[0]);
		glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof(data), data, GL_DYNAMIC_COPY);
		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf[0]);
		if (step == 1) {
			for (int i = 0; i < 256; i++) {
				data[i] = 1000u + 5u * (uint32_t)i;
			}
			glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf[1]);
			glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof(data), data, GL_STATIC_DRAW);
			glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, buf[1]);
		}
		glDispatchCompute(4, 1, 1);
		glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
		glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf[0]);
		const uint32_t *r = glMapBufferRange(GL_SHADER_STORAGE_BUFFER, 0, sizeof(data), GL_MAP_READ_BIT);
		int right = 0, untouched = 0, first = -1;
		for (int i = 0; r != NULL && i < 256; i++) {
			uint32_t want = step == 0 ? 7u + 3u * (uint32_t)i : 1001u + 5u * (uint32_t)i;
			if (r[i] == want) {
				right++;
			} else {
				untouched += r[i] == 0xdeadbeefu;
				if (first < 0) {
					first = i;
				}
			}
		}
		fprintf(stderr, "sweetgl-pan-test: %s: err %#x, map %s: %d of 256 right, %d untouched", step == 0 ?
		    "2 compute writes 7+3i" : "3 compute adds 1 to a CPU-filled buffer", glGetError(), r ? "ok" : "FAILED",
		    right, untouched);
		if (first >= 0 && r != NULL) {
			fprintf(stderr, " (first wrong [%d] = %#x)", first, r[first]);
		}
		fprintf(stderr, " -> %s\n", right == 256 ? "OK" : "WRONG");
		ok &= right == 256;
		if (r != NULL) {
			glUnmapBuffer(GL_SHADER_STORAGE_BUFFER);
		}
		glUseProgram(0);
		glDeleteProgram(p);
	}
	glDeleteBuffers(2, buf);
	return ok;
}

/* red triangle over the lower-left half of a blue 64x64 target: (16,16) red, (48,48) blue */
static int
triangle_test(int from_buffer)
{
	static const char *vs_id =
	    "#version 300 es\nvoid main() {\n"
	    "  vec2 p = vec2(gl_VertexID == 1 ? 1.0 : -1.0, gl_VertexID == 2 ? 1.0 : -1.0);\n"
	    "  gl_Position = vec4(p, 0.0, 1.0);\n}\n";
	static const char *vs_buf =
	    "#version 300 es\nlayout(location = 0) in vec2 p;\nvoid main() { gl_Position = vec4(p, 0.0, 1.0); }\n";
	static const char *fs =
	    "#version 300 es\nprecision mediump float;\nout vec4 c;\nvoid main() { c = vec4(1.0, 0.0, 0.0, 1.0); }\n";
	static const float tri[] = { -1, -1, 1, -1, -1, 1 };
	color_fbo(0);
	GLuint p = program(from_buffer ? vs_buf : vs_id, fs, NULL);
	glUseProgram(p);
	GLuint vbo = 0;
	if (from_buffer) {
		glGenBuffers(1, &vbo);
		glBindBuffer(GL_ARRAY_BUFFER, vbo);
		glBufferData(GL_ARRAY_BUFFER, sizeof(tri), tri, GL_STATIC_DRAW);
		glEnableVertexAttribArray(0);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
	}
	glClearColor(0, 0, 1, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	read_back();
	GLenum err = glGetError();
	const uint8_t *a = &px[(16 * 64 + 16) * 4], *b = &px[(48 * 64 + 48) * 4];
	int red = 0, blue = 0;
	for (int i = 0; i < 64 * 64; i++) {
		const uint8_t *q = &px[i * 4];
		red += q[0] == 255 && q[1] == 0 && q[2] == 0 && q[3] == 255;
		blue += q[0] == 0 && q[1] == 0 && q[2] == 255 && q[3] == 255;
	}
	int ok = err == GL_NO_ERROR && a[0] == 255 && a[1] == 0 && a[2] == 0 && a[3] == 255 && b[0] == 0 && b[1] == 0 &&
	    b[2] == 255 && b[3] == 255;
	fprintf(stderr, "sweetgl-pan-test: %s: err %#x: (16,16) %02x%02x%02x%02x (48,48) %02x%02x%02x%02x, %d red, %d "
	    "blue of 4096 -> %s\n", from_buffer ? "5 triangle from a vertex buffer" : "4 triangle from gl_VertexID", err,
	    a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3], red, blue, ok ? "OK" : "WRONG");
	if (from_buffer) {
		glDisableVertexAttribArray(0);
		glDeleteBuffers(1, &vbo);
	}
	glUseProgram(0);
	glDeleteProgram(p);
	return ok;
}

bool sgl_test_bind_iosurface(IOSurfaceRef s, GLenum target);

static IOSurfaceRef
new_surface(int w, int h)
{
	int bpe = 4, bpr = w * 4, fmt = 'BGRA';
	const void *k[] = { kIOSurfaceWidth, kIOSurfaceHeight, kIOSurfaceBytesPerElement, kIOSurfaceBytesPerRow,
		            kIOSurfacePixelFormat };
	CFNumberRef v[5] = { CFNumberCreate(NULL, kCFNumberIntType, &w), CFNumberCreate(NULL, kCFNumberIntType, &h),
		             CFNumberCreate(NULL, kCFNumberIntType, &bpe), CFNumberCreate(NULL, kCFNumberIntType, &bpr),
		             CFNumberCreate(NULL, kCFNumberIntType, &fmt) };
	CFDictionaryRef d = CFDictionaryCreate(NULL, k, (const void **)v, 5, &kCFTypeDictionaryKeyCallBacks,
	    &kCFTypeDictionaryValueCallBacks);
	IOSurfaceRef s = IOSurfaceCreate(d);
	CFRelease(d);
	for (int i = 0; i < 5; i++) {
		CFRelease(v[i]);
	}
	return s;
}

static int
surface_tests(void)
{
	static const char *vs_id =
	    "#version 300 es\nvoid main() {\n"
	    "  vec2 p = vec2(gl_VertexID == 1 ? 1.0 : -1.0, gl_VertexID == 2 ? 1.0 : -1.0);\n"
	    "  gl_Position = vec4(p, 0.0, 1.0);\n}\n";
	static const char *fs_red =
	    "#version 300 es\nprecision mediump float;\nout vec4 c;\nvoid main() { c = vec4(1.0, 0.0, 0.0, 1.0); }\n";
	static const char *vs_quad =
	    "#version 300 es\nout vec2 uv;\nvoid main() {\n"
	    "  vec2 p = vec2((gl_VertexID & 1) != 0 ? 1.0 : -1.0, (gl_VertexID & 2) != 0 ? 1.0 : -1.0);\n"
	    "  uv = p * 0.5 + 0.5;\n  gl_Position = vec4(p, 0.0, 1.0);\n}\n";
	static const char *fs_tex =
	    "#version 300 es\nprecision mediump float;\nin vec2 uv;\nuniform sampler2D t;\nout vec4 c;\n"
	    "void main() { c = texture(t, uv); }\n";
	int ok = 1;

	/* 7a: the GPU renders into a surface; the CPU reads it */
	IOSurfaceRef s = new_surface(64, 64);
	if (s == NULL) {
		fprintf(stderr, "sweetgl-pan-test: 7 IOSurfaceCreate failed -> WRONG\n");
		return 0;
	}
	GLuint tex, fbo;
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	bool bound = sgl_test_bind_iosurface(s, GL_TEXTURE_2D);
	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
	GLenum fbs = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	glViewport(0, 0, 64, 64);
	GLuint p = program(vs_id, fs_red, NULL);
	glUseProgram(p);
	glClearColor(0, 0, 1, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	glFinish();
	IOSurfaceLock(s, kIOSurfaceLockReadOnly, NULL);
	const uint8_t *m = IOSurfaceGetBaseAddress(s);
	size_t bpr = IOSurfaceGetBytesPerRow(s);
	int red = 0, blue = 0;
	for (int y = 0; y < 64; y++) {
		for (int x = 0; x < 64; x++) {
			const uint8_t *q = m + y * bpr + x * 4;        /* B G R A */
			red += q[0] == 0 && q[1] == 0 && q[2] == 255 && q[3] == 255;
			blue += q[0] == 255 && q[1] == 0 && q[2] == 0 && q[3] == 255;
		}
	}
	fprintf(stderr, "sweetgl-pan-test: 7a GPU draws into IOSurface %u (bound %d, fbo %#x, err %#x): row 0 starts "
	    "%02x%02x%02x%02x, %d red, %d blue of 4096 -> %s\n", IOSurfaceGetID(s), bound, fbs, glGetError(), m[0], m[1],
	    m[2], m[3], red, blue, red > 1900 && red < 2200 && red + blue == 4096 ? "OK" : "WRONG");
	ok &= red > 1900 && red < 2200 && red + blue == 4096;
	IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, NULL);
	glUseProgram(0);
	glDeleteProgram(p);
	glDeleteFramebuffers(1, &fbo);
	glDeleteTextures(1, &tex);
	CFRelease(s);

	/* 7b: the CPU fills a surface (green, a white top-left texel); the GPU samples it into a texture */
	s = new_surface(64, 64);
	IOSurfaceLock(s, 0, NULL);
	uint8_t *w = IOSurfaceGetBaseAddress(s);
	bpr = IOSurfaceGetBytesPerRow(s);
	for (int y = 0; y < 64; y++) {
		for (int x = 0; x < 64; x++) {
			uint8_t *q = w + y * bpr + x * 4;
			q[0] = 0, q[1] = 255, q[2] = 0, q[3] = 255;
		}
	}
	IOSurfaceUnlock(s, 0, NULL);
	GLuint src;
	glGenTextures(1, &src);
	glBindTexture(GL_TEXTURE_2D, src);
	bound = sgl_test_bind_iosurface(s, GL_TEXTURE_2D);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	color_fbo(0);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, src);
	p = program(vs_quad, fs_tex, NULL);
	glUseProgram(p);
	glUniform1i(glGetUniformLocation(p, "t"), 0);
	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	read_back();
	ok &= check("7b CPU-filled IOSurface sampled by the GPU (green)", 0, 255, 0, 255, glGetError());
	fprintf(stderr, "sweetgl-pan-test: 7b surface %u bound %d\n", IOSurfaceGetID(s), bound);
	glUseProgram(0);
	glDeleteProgram(p);
	glDeleteTextures(1, &src);
	CFRelease(s);
	return ok;
}

int
main(int argc, char **argv)
{
	setenv("SWEETGL_STDERR", "1", 1);
	setenv("SWEET_PANTHOR_DEBUG", "1", 0);
	setenv("SGLDRIVER", "panfrost", 0);     /* the combined build: the GPU unless asked otherwise */
	if (argc > 1 && strcmp(argv[1], "-") != 0) {
		setenv("PAN_MESA_DEBUG", argv[1], 1);
	}
	const char *steps = argc > 2 ? argv[2] : "1234567";
	if (!sweetgl_init()) {
		fprintf(stderr, "sweetgl-pan-test: no GPU screen (SweetMali service, firmware?)\n");
		return 1;
	}
	struct sweetgl_ctx *c = sweetgl_create(3, NULL);
	if (c == NULL || !sweetgl_make_current(c)) {
		fprintf(stderr, "sweetgl-pan-test: no context\n");
		return 1;
	}
	int r1 = strchr(steps, '1') ? clear_tests() : 1;
	int r2 = strchr(steps, '2') || strchr(steps, '3') ? compute_tests() : 1;
	int r4 = strchr(steps, '4') ? triangle_test(0) : 1;
	int r5 = strchr(steps, '5') ? triangle_test(1) : 1;
	int r7 = strchr(steps, '7') ? surface_tests() : 1;
	sweetgl_make_current(NULL);
	sweetgl_destroy(c);
	int ok = strchr(steps, '6') ? sweetgl_selftest() : r1 && r2 && r4 && r5;
	fprintf(stderr, "sweetgl-pan-test: clears %s, compute %s, triangle from gl_VertexID %s, from a buffer %s, "
	    "selftest %s, IOSurfaces %s\n", r1 ? "OK" : "WRONG", r2 ? "OK" : "WRONG", r4 ? "OK" : "WRONG",
	    r5 ? "OK" : "WRONG", ok ? "OK" : "WRONG", r7 ? "OK" : "WRONG");
	printf("%s\n", ok ? "SELFTEST OK" : "SELFTEST FAILED");
	return ok ? 0 : 2;
}
