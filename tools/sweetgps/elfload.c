/*
 * sweetgps: a minimal ELF64 (AArch64, Linux/bionic) shared-object loader for iOS.
 *
 * Loads MediaTek's libmnl.so into one MAP_JIT region, applies its relocations
 * (Android RELR, RELA, JMPREL: RELATIVE / GLOB_DAT / JUMP_SLOT / ABS64), binds its
 * imports to our bionic shim (bionic.c), rewrites every `mrs Xn, TPIDR_EL0` (the
 * stack-protector reads, bionic keeps the guard at TLS slot 5 = +0x28) into
 * `adrp Xn, <guard page>`, and runs its constructors.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <libkern/OSCacheControl.h>
#include "sweetgps.h"

#define PT_LOAD 1
#define PT_DYNAMIC 2
#define PF_X 1
#define SHT_DYNSYM 11

typedef struct {
	unsigned char e_ident[16];
	uint16_t e_type, e_machine;
	uint32_t e_version;
	uint64_t e_entry, e_phoff, e_shoff;
	uint32_t e_flags;
	uint16_t e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx;
} Ehdr;
typedef struct {
	uint32_t p_type, p_flags;
	uint64_t p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align;
} Phdr;
typedef struct {
	uint32_t sh_name, sh_type;
	uint64_t sh_flags, sh_addr, sh_offset, sh_size;
	uint32_t sh_link, sh_info;
	uint64_t sh_addralign, sh_entsize;
} Shdr;
typedef struct {
	uint32_t st_name;
	unsigned char st_info, st_other;
	uint16_t st_shndx;
	uint64_t st_value, st_size;
} Sym;
typedef struct {
	uint64_t r_offset, r_info;
	int64_t r_addend;
} Rela;

#define DT_NULL 0
#define DT_PLTRELSZ 2
#define DT_STRTAB 5
#define DT_SYMTAB 6
#define DT_RELA 7
#define DT_RELASZ 8
#define DT_INIT 12
#define DT_JMPREL 23
#define DT_INIT_ARRAY 25
#define DT_INIT_ARRAYSZ 27
#define DT_RELRSZ 35
#define DT_RELR 36
#define DT_ANDROID_RELR 0x6fffe000
#define DT_ANDROID_RELRSZ 0x6fffe001

#define R_AARCH64_ABS64 257
#define R_AARCH64_GLOB_DAT 1025
#define R_AARCH64_JUMP_SLOT 1026
#define R_AARCH64_RELATIVE 1027

uint8_t *lm_base;
size_t lm_span;
uint64_t *lm_guard_page;
static Sym *lm_syms;
static size_t lm_nsyms;
static const char *lm_strs;

void *
lm_dlsym(const char *name)
{
	for (size_t i = 1; i < lm_nsyms; i++) {
		if (lm_syms[i].st_shndx != 0 && strcmp(lm_strs + lm_syms[i].st_name, name) == 0) {
			return lm_base + lm_syms[i].st_value;
		}
	}
	return NULL;
}

static int
lm_fail(char *err, size_t n, const char *fmt, const char *s)
{
	snprintf(err, n, fmt, s);
	return -1;
}

int
lm_load(const char *path, void *(*resolve)(const char *name), char *err, size_t errlen)
{
	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		return lm_fail(err, errlen, "open %s failed", path);
	}
	struct stat st;
	fstat(fd, &st);
	uint8_t *f = malloc((size_t)st.st_size);
	if (f == NULL || read(fd, f, (size_t)st.st_size) != st.st_size) {
		close(fd);
		return lm_fail(err, errlen, "read %s failed", path);
	}
	close(fd);
	Ehdr *eh = (Ehdr *)f;
	if (memcmp(eh->e_ident, "\177ELF\2\1", 6) != 0 || eh->e_machine != 183) {
		return lm_fail(err, errlen, "%s: not an AArch64 ELF64", path);
	}
	Phdr *ph = (Phdr *)(f + eh->e_phoff);
	uint64_t top = 0;
	for (int i = 0; i < eh->e_phnum; i++) {
		if (ph[i].p_type == PT_LOAD && ph[i].p_vaddr + ph[i].p_memsz > top) {
			top = ph[i].p_vaddr + ph[i].p_memsz;
		}
	}
	lm_span = (size_t)((top + 0x3fff) & ~0x3fffULL);
	size_t total = lm_span + 0x4000;                        /* + the stack-guard page */
	lm_base = mmap(NULL, total, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
	if (lm_base == MAP_FAILED) {
		snprintf(err, errlen, "mmap MAP_JIT %zu bytes: %s", total, strerror(errno));
		return -1;
	}
	lm_guard_page = (uint64_t *)(lm_base + lm_span);
	uint64_t guard = ((uint64_t)arc4random() << 32) | arc4random();
	guard &= ~0xffULL;                                      /* as bionic: a zero low byte stops string overruns */
	lm_guard_page[5] = guard;                               /* TLS_SLOT_STACK_GUARD = 5 -> +0x28 */
	Phdr *dyn = NULL;
	for (int i = 0; i < eh->e_phnum; i++) {
		if (ph[i].p_type == PT_LOAD) {
			memcpy(lm_base + ph[i].p_vaddr, f + ph[i].p_offset, (size_t)ph[i].p_filesz);
		} else if (ph[i].p_type == PT_DYNAMIC) {
			dyn = &ph[i];
		}
	}
	if (dyn == NULL) {
		return lm_fail(err, errlen, "%s: no PT_DYNAMIC", path);
	}
	/* the dynamic symbol table's size, from the section headers */
	Shdr *sh = (Shdr *)(f + eh->e_shoff);
	for (int i = 0; i < eh->e_shnum && eh->e_shoff != 0; i++) {
		if (sh[i].sh_type == SHT_DYNSYM) {
			lm_nsyms = (size_t)(sh[i].sh_size / sizeof(Sym));
		}
	}
	uint64_t relr = 0, relrsz = 0, rela = 0, relasz = 0, jmprel = 0, pltrelsz = 0, init = 0, inita = 0, initasz = 0;
	for (uint64_t *d = (uint64_t *)(lm_base + dyn->p_vaddr); d[0] != DT_NULL; d += 2) {
		switch (d[0]) {
		case DT_STRTAB: lm_strs = (const char *)(lm_base + d[1]); break;
		case DT_SYMTAB: lm_syms = (Sym *)(lm_base + d[1]); break;
		case DT_RELA: rela = d[1]; break;
		case DT_RELASZ: relasz = d[1]; break;
		case DT_JMPREL: jmprel = d[1]; break;
		case DT_PLTRELSZ: pltrelsz = d[1]; break;
		case DT_RELR: case DT_ANDROID_RELR: relr = d[1]; break;
		case DT_RELRSZ: case DT_ANDROID_RELRSZ: relrsz = d[1]; break;
		case DT_INIT: init = d[1]; break;
		case DT_INIT_ARRAY: inita = d[1]; break;
		case DT_INIT_ARRAYSZ: initasz = d[1]; break;
		}
	}
	if (lm_syms == NULL || lm_strs == NULL || lm_nsyms == 0) {
		return lm_fail(err, errlen, "%s: no dynamic symbols", path);
	}
	int nrel = 0, nmiss = 0;
	/* RELR: a list of addresses and bitmaps, each word gets the load base added */
	if (relr != 0) {
		uint64_t *e = (uint64_t *)(lm_base + relr), *where = NULL;
		for (size_t i = 0; i < relrsz / 8; i++) {
			if ((e[i] & 1) == 0) {
				where = (uint64_t *)(lm_base + e[i]);
				*where++ += (uint64_t)lm_base;
				nrel++;
			} else {
				uint64_t bits = e[i] >> 1;
				for (int b = 0; bits != 0; b++, bits >>= 1) {
					if (bits & 1) {
						where[b] += (uint64_t)lm_base;
						nrel++;
					}
				}
				where += 63;
			}
		}
	}
	missing_names[0] = '\0';
	for (int pass = 0; pass < 2; pass++) {
		Rela *r = (Rela *)(lm_base + (pass == 0 ? rela : jmprel));
		size_t n = (size_t)((pass == 0 ? relasz : pltrelsz) / sizeof(Rela));
		if ((pass == 0 ? rela : jmprel) == 0) {
			continue;
		}
		for (size_t i = 0; i < n; i++) {
			uint32_t type = (uint32_t)r[i].r_info;
			uint32_t si = (uint32_t)(r[i].r_info >> 32);
			uint64_t *where = (uint64_t *)(lm_base + r[i].r_offset);
			if (type == R_AARCH64_RELATIVE) {
				*where = (uint64_t)lm_base + (uint64_t)r[i].r_addend;
				nrel++;
				continue;
			}
			if (type != R_AARCH64_GLOB_DAT && type != R_AARCH64_JUMP_SLOT && type != R_AARCH64_ABS64) {
				snprintf(err, errlen, "unsupported relocation type %u", type);
				return -1;
			}
			Sym *s = &lm_syms[si];
			const char *name = lm_strs + s->st_name;
			void *addr;
			if (s->st_shndx != 0) {
				addr = lm_base + s->st_value;
			} else {
				addr = resolve(name);
				if (addr == NULL) {
					nmiss++;
					if (strlen(missing_names) + strlen(name) + 2 < sizeof(missing_names)) {
						strcat(missing_names, name);
						strcat(missing_names, " ");
					}
					addr = (void *)sg_missing_import;
				}
			}
			*where = (uint64_t)addr + (uint64_t)r[i].r_addend;
			nrel++;
		}
	}
	/* stack protector: mrs Xn, TPIDR_EL0 -> adrp Xn, guard page (Darwin keeps the CPU number there) */
	int npatch = 0;
	for (int i = 0; i < eh->e_phnum; i++) {
		if (ph[i].p_type != PT_LOAD || (ph[i].p_flags & PF_X) == 0) {
			continue;
		}
		uint32_t *w = (uint32_t *)(lm_base + ph[i].p_vaddr);
		for (size_t k = 0; k < ph[i].p_filesz / 4; k++) {
			if ((w[k] & 0xffffffe0u) == 0xd53bd040u) {
				int64_t pc_page = (int64_t)((uint64_t)&w[k] >> 12);
				int64_t delta = (int64_t)((uint64_t)lm_guard_page >> 12) - pc_page;
				uint32_t rd = w[k] & 31u;
				w[k] = 0x90000000u | ((uint32_t)(delta & 3) << 29) | ((uint32_t)((delta >> 2) & 0x7ffff) << 5) | rd;
				npatch++;
			}
		}
	}
	sys_icache_invalidate(lm_base, lm_span);
	sg_log("loader: %s at %p (%#zx bytes), %d relocations, %d imports missing%s%s, %d TPIDR_EL0 reads -> guard page",
	    path, lm_base, lm_span, nrel, nmiss, nmiss ? ": " : "", missing_names, npatch);
	free(f);
	if (init != 0) {
		((void (*)(int, char **, char **))(lm_base + init))(0, NULL, NULL);
	}
	if (inita != 0) {
		uint64_t *a = (uint64_t *)(lm_base + inita);
		for (size_t i = 0; i < initasz / 8; i++) {
			if (a[i] != 0 && a[i] != (uint64_t)-1) {
				((void (*)(int, char **, char **))a[i])(0, NULL, NULL);
			}
		}
	}
	return nmiss;
}
