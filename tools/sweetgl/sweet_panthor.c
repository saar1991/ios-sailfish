/*
 * libdrm + the Panthor DRM uAPI for Mesa panfrost on iOS (wp210: Mali-G610 MC6, CSF), on the SweetMali service
 * (xnu iokit/Kernel/arm/SweetMali.cpp, selectors in tools/sweetmali/sweetmali.h), the way sweet_drm.c answered
 * freedreno's msm calls with SweetGPU on the Pixel.
 *
 * The kernel provides Panthor's objects (VMs, bos, groups, per-queue sync objects, tiler heaps); this file adds
 * what panthor keeps in DRM core:
 *   - DRM syncobjs, binary and timeline, as lists of fences; a fence is (group, queue, job sequence number) and
 *     signals when that queue's sync object reaches the number (SM_SEQNO / SM_WAIT).
 *   - GROUP_SUBMIT waits: fences on the same queue are ordered by the queue itself; others are waited for on
 *     the CPU before the job goes in. Signals: the job's fence.
 *   - VM_BIND is synchronous: its signal operations get signalled fences.
 *   - mmap: the kernel already mapped each bo into this task (cached; it pushes our writes out at submit, and
 *     mesa-pan.patch has panfrost_bo_wait() call sweet_panthor_bo_gpu_done() before the CPU reads GPU writes).
 *   - LATEST_FLUSH_ID: a page of zeroes (every job flushes and invalidates the GPU caches first).
 * Sync files and dma-bufs do not exist here (-ENOSYS).
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <stdbool.h>
#include <mach/mach.h>
#include <mach/vm_page_size.h>
#include <IOKit/IOKitLib.h>

#include "xf86drm.h"
#include "drm-uapi/panthor_drm.h"
#include "sweet_drm.h"
#include "sweetmali.h"

#define MMAP_SHIFT      24              /* fake mmap offsets: handle << 24 (below Panthor's user MMIO offsets) */
#define WP210_GROUPS_MAX 8              /* group handles 1..8 (CSG slots) */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static io_connect_t conn;
static struct sm_query query;

/* SWEET_PANTHOR_DEBUG=1: every kernel object, submit and wait in the sweetgl log */
static int dbg = -1;
#define DBG(...) do { if (dbg) sweet_drm_log(__VA_ARGS__); } while (0)
/* SWEET_PANTHOR_FLUSHALL=1: before each submit, push every bo out of the CPU caches (not only the pages the
 * kernel saw written) */
static int flushall;
/* SWEET_PANTHOR_DUMP=1: each submit waits for its job, then the tiler heaps (context, first chunk's start and
 * top) and the no-mmap bos (the geometry buffer) as the GPU sees them are logged (xnu 0325 DEBUG_READ) */
static int dumpmode;
struct dump_heap {
	uint32_t vm;
	uint64_t ctx, chunk, chunk_size;
};
static struct dump_heap dheaps[4];
static uint32_t ndheaps;
struct dump_range {
	uint32_t vm;
	uint64_t va, size;
};
static struct dump_range dranges[8];
static uint32_t ndranges;
/* SWEET_PANTHOR_HANG_S (default 5, 0: never): a wait for one GPU job that lasts this long, or a group the kernel
 * reports broken (a fault, or xnu 0328's progress timeout), is reported (the queue's state from QUEUE_STATE, the
 * commands around its CMD_PTR, the sync object it waits on, this thread's stack) and ends in sweetgl_gpu_failed()
 * (no GPU from the next start). */
static int hang_s = 5;
/* SWEET_PANTHOR_CACHED=1: bos as before 0330 (cached, flushed at submits and invalidated after GPU writes) */
static int bo_cached;
static uint32_t group_vm[WP210_GROUPS_MAX + 1];
/* xnu 0332 GROUP_SYNC_MAP: each group's sync objects (per queue: u64 completed, u32 status), mapped read-only
 * and uncached: fence checks read them instead of two calls (SEQNO, GROUP_STATE). NULL: ask the kernel. */
static volatile uint8_t *group_sync[WP210_GROUPS_MAX + 1];
static uint32_t group_sync_stride[WP210_GROUPS_MAX + 1];
static uint32_t group_reported[WP210_GROUPS_MAX + 1];  /* generation + 1 already reported */
static void dump_gva(uint32_t vm, uint64_t va, uint64_t size, const char *what, uint32_t max);

/* ---------------------------------------------------------------- kernel calls */

static int
sm_call(uint32_t sel, const uint64_t *in, uint32_t nin, uint64_t *out, uint32_t nout)
{
	uint32_t n = nout;
	kern_return_t kr = IOConnectCallScalarMethod(conn, sel, in, nin, out, out ? &n : NULL);
	if (kr == KERN_SUCCESS) {
		return 0;
	}
	return kr == kIOReturnNoMemory ? -ENOMEM : kr == kIOReturnBadArgument ? -EINVAL : kr == kIOReturnTimeout ?
	       -ETIME : kr == kIOReturnBusy ? -EBUSY : kr == kIOReturnNoResources ? -ENOSPC : -EIO;
}

static void
connect_locked(void)
{
	if (conn != 0) {
		return;
	}
	io_service_t svc = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("SweetMali"));
	if (svc == 0) {
		return;
	}
	if (IOServiceOpen(svc, mach_task_self(), 0, &conn) != KERN_SUCCESS) {
		conn = 0;
	}
	IOObjectRelease(svc);
	size_t qs = sizeof(query);
	if (conn != 0 && IOConnectCallStructMethod(conn, SM_QUERY, NULL, 0, &query, &qs) != KERN_SUCCESS) {
		sweet_drm_log("sweetgl: SweetMali query failed (firmware in /var/mobile/gpu?)");
		IOServiceClose(conn);
		conn = 0;
	}
}

int
sweet_panthor_open(void)
{
	pthread_mutex_lock(&lock);
	connect_locked();
	int ok = conn != 0;
	pthread_mutex_unlock(&lock);
	if (!ok) {
		return -1;
	}
	const char *e = getenv("SWEET_PANTHOR_DEBUG");
	dbg = e != NULL && e[0] == '1';
	e = getenv("SWEET_PANTHOR_FLUSHALL");
	flushall = e != NULL && e[0] == '1';
	if (flushall) {
		sweet_drm_log("sweetgl: SWEET_PANTHOR_FLUSHALL: every bo is flushed before each submit");
	}
	e = getenv("SWEET_PANTHOR_CACHED");
	bo_cached = e != NULL && e[0] == '1';
	e = getenv("SWEET_PANTHOR_HANG_S");
	if (e != NULL) {
		hang_s = atoi(e);
	}
	e = getenv("SWEET_PANTHOR_DUMP");
	dumpmode = e != NULL && e[0] == '1';
	if (dumpmode) {
		sweet_drm_log("sweetgl: SWEET_PANTHOR_DUMP: submits wait, then tiler heaps and geometry buffers are logged");
	}
	sweet_drm_log("sweetgl: SweetMali: GPU %#x, %u cores, %u CS registers", query.gpu.gpu_id,
	    __builtin_popcountll(query.gpu.shader_present), query.csif.cs_reg_count);
	return open("/dev/null", O_RDWR | O_CLOEXEC);
}

/* ---------------------------------------------------------------- bos */

struct sbo {
	uint64_t map, size;
	uint32_t flags;         /* DRM_PANTHOR_BO_* */
	uint32_t sid;           /* imports: the IOSurface id */
	bool wc;                /* write-combined for the CPU (xnu 0330): no cache maintenance */
	uint64_t va;            /* where Mesa bound it in its VM (VM_BIND), minus the bo offset */
};


static struct sbo *bos;                 /* index = kernel handle */
static uint32_t nbos;

static void
bo_set_locked(uint32_t h, uint64_t map, uint64_t size)
{
	if (h >= nbos) {
		uint32_t n = nbos ? nbos : 256;
		while (n <= h) {
			n *= 2;
		}
		bos = realloc(bos, n * sizeof(bos[0]));
		memset(bos + nbos, 0, (n - nbos) * sizeof(bos[0]));
		nbos = n;
	}
	bos[h] = (struct sbo){ .map = map, .size = size };
}

void *sweet_panthor_bo_map(int fd, uint64_t offset);
void *
sweet_panthor_bo_map(int fd, uint64_t offset)
{
	(void)fd;
	static uint32_t zero_page[4096] __attribute__((aligned(16384)));
	if (offset == DRM_PANTHOR_USER_FLUSH_ID_MMIO_OFFSET) {
		return zero_page;
	}
	uint64_t h = offset >> MMAP_SHIFT;
	pthread_mutex_lock(&lock);
	void *p = h < nbos && bos[h].map ? (void *)(uintptr_t)bos[h].map : MAP_FAILED;
	pthread_mutex_unlock(&lock);
	return p;
}

/* the GPU address of a bo (SweetMetal: shaders reach Metal buffers by address); 0 if not bound */
uint64_t sweet_panthor_bo_va(uint32_t handle);
uint64_t
sweet_panthor_bo_va(uint32_t handle)
{
	pthread_mutex_lock(&lock);
	uint64_t va = handle < nbos ? bos[handle].va : 0;
	pthread_mutex_unlock(&lock);
	return va;
}

/* the GPU wrote the bo and we waited for it: drop the CPU's (stale) lines before reading */
void sweet_panthor_bo_gpu_done(int fd, uint32_t handle);
void
sweet_panthor_bo_gpu_done(int fd, uint32_t handle)
{
	(void)fd;
	pthread_mutex_lock(&lock);
	uint64_t size = handle < nbos && !bos[handle].wc ? bos[handle].size : 0;
	pthread_mutex_unlock(&lock);
	if (size != 0) {
		uint64_t in[4] = { handle, 0, size, 1 };
		int r = sm_call(SM_BO_SYNC, in, 4, NULL, 0);
		DBG("sweetgl: pan bo %u gpu done: invalidate %#llx bytes: %d", handle, (unsigned long long)size, r);
	}
}

/* A bo for an IOSurface's memory (xnu 0327 BO_IMPORT); map: the caller's mapping of the surface (its start page is
 * the bo's CPU mapping). 0 or -errno. */
int
sweet_panthor_import_iosurface(uint32_t surface_id, uint64_t map, uint32_t *handle, uint64_t *size)
{
	if (conn == 0) {
		return -ENODEV;
	}
	uint64_t in[1] = { surface_id }, out[2];
	int r = sm_call(SM_BO_IMPORT, in, 1, out, 2);
	DBG("sweetgl: pan BO_IMPORT surface %u (mapped at %#llx): %d: bo %u, %#llx bytes", surface_id,
	    (unsigned long long)map, r, r == 0 ? (uint32_t)out[0] : 0, (unsigned long long)(r == 0 ? out[1] : 0));
	if (r != 0) {
		return r;
	}
	pthread_mutex_lock(&lock);
	bo_set_locked((uint32_t)out[0], map & ~(uint64_t)vm_page_mask, out[1]);
	bos[out[0]].sid = surface_id;
	pthread_mutex_unlock(&lock);
	*handle = (uint32_t)out[0];
	*size = out[1];
	return 0;
}

/*
 * The GPU finished writing IOSurface surface_id (EAGL's flush, after glFinish): drop the CPU's cached copies of
 * its lines, so CPU readers (the kernel's framebuffer copy, by its own mapping) see the GPU's pixels. Clean +
 * invalidate by physical address reaches every alias.
 */
void sweet_panthor_surface_written(uint32_t surface_id);
void
sweet_panthor_surface_written(uint32_t surface_id)
{
	uint32_t h = 0;
	uint64_t size = 0;
	pthread_mutex_lock(&lock);
	for (uint32_t i = 1; i < nbos && h == 0; i++) {
		if (bos[i].sid == surface_id && bos[i].size != 0) {
			h = i;
			size = bos[i].size;
		}
	}
	pthread_mutex_unlock(&lock);
	if (h == 0) {
		return;
	}
	/*
	 * xnu 0331: op 2 only marks the surface GPU-drawn; its CPU readers (a lock, the panel copy) drop their cache
	 * lines when they read. Before, every drawn surface was invalidated after every frame (op 1): 17% of
	 * backboardd's time in sweetlog-a. On an older kernel op 2 fails: op 1 from then on.
	 */
	static int mark_ok = 1;
	if (mark_ok && !bo_cached) {
		uint64_t in[4] = { h, 0, size, 2 };
		if (sm_call(SM_BO_SYNC, in, 4, NULL, 0) == 0) {
			return;
		}
		mark_ok = 0;
		sweet_drm_log("sweetgl: BO_SYNC op 2 (mark GPU-drawn) not supported: invalidating drawn surfaces");
	}
	uint64_t in[4] = { h, 0, size, 1 };
	(void)sm_call(SM_BO_SYNC, in, 4, NULL, 0);
}

/*
 * dma-buf stand-ins: Mesa panfrost imports and exports bos through fds (drmPrimeFDToHandle, then the size by
 * lseek: mesa-pan.patch asks sweet_panthor_fd_size instead). An fd here is a dup of /dev/null remembered with
 * its bo; its owner closes it. A recycled fd number is simply re-registered.
 */
struct prime_fd {
	int fd;
	uint32_t handle;
	uint64_t size;
};
static struct prime_fd primes[64];

int sweet_panthor_handle_fd(uint32_t handle);
int
sweet_panthor_handle_fd(uint32_t handle)
{
	int fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return -1;
	}
	pthread_mutex_lock(&lock);
	int slot = -1;
	for (int i = 0; i < 64; i++) {
		if (primes[i].handle != 0 && primes[i].fd == fd) {
			primes[i].handle = 0;   /* a closed fd's number, reused */
		}
		if (primes[i].handle == 0 && slot < 0) {
			slot = i;
		}
	}
	if (slot < 0) {
		slot = fd % 64;                 /* full: evict */
	}
	primes[slot] = (struct prime_fd){ .fd = fd, .handle = handle, .size = handle < nbos ? bos[handle].size : 0 };
	pthread_mutex_unlock(&lock);
	return fd;
}

size_t sweet_panthor_fd_size(int fd);
size_t
sweet_panthor_fd_size(int fd)
{
	size_t size = 0;
	pthread_mutex_lock(&lock);
	for (uint32_t i = 0; i < 64; i++) {
		if (primes[i].handle != 0 && primes[i].fd == fd) {
			size = primes[i].size;
		}
	}
	pthread_mutex_unlock(&lock);
	return size;
}

/* ---------------------------------------------------------------- fences */

struct fence {
	uint32_t group, queue;          /* group 0: signalled */
	uint32_t gen;                   /* group_gen[group] when submitted */
	uint64_t seqno;
};

static uint64_t done_seq[WP210_GROUPS_MAX + 1][8];   /* completed sequence numbers seen, per group/queue */
/* Bumped when a group handle is destroyed: the kernel reuses handles, and a new group's sequence numbers start
 * again at 1, so fences of the old group (now gone, so done) must not be read against the new one */
static uint32_t group_gen[WP210_GROUPS_MAX + 1];

static void
group_gone(uint32_t h)
{
	if (h >= 1 && h <= WP210_GROUPS_MAX) {
		pthread_mutex_lock(&lock);
		group_gen[h]++;
		memset(done_seq[h], 0, sizeof(done_seq[h]));
		pthread_mutex_unlock(&lock);
	}
}

static int64_t
now_ns(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000000ll + ts.tv_nsec;
}

/*
 * A job that does not finish or a broken group: everything the kernel knows about the queue into the log, then
 * sweetgl_gpu_failed() (backboardd: no GPU from the next start, abort). Once per group generation.
 */
static void
gpu_failure(const struct fence *f, int64_t waited_ns, const char *why)
{
	if (f->group == 0 || f->group > WP210_GROUPS_MAX || group_reported[f->group] == f->gen + 1) {
		return;
	}
	group_reported[f->group] = f->gen + 1;
	uint64_t in[2] = { f->group, f->queue }, sq[2] = { 0 }, st[2] = { 0 }, qs[8] = { 0 };
	int rs = sm_call(SM_SEQNO, in, 2, sq, 2);
	int rg = sm_call(SM_GROUP_STATE, in, 1, st, 2);
	int rq = sm_call(SM_QUEUE_STATE, in, 2, qs, 8);
	sweet_drm_log("sweetgl: GPU FAILURE: %s: group %u queue %u job %llu (waited %lld ms): completed %llu, submitted %llu "
	    "(%d); group state %#llx, fatal queues %#llx (%d)", why, f->group, f->queue, (unsigned long long)f->seqno,
	    (long long)(waited_ns / 1000000), (unsigned long long)sq[0], (unsigned long long)sq[1], rs,
	    (unsigned long long)st[0], (unsigned long long)st[1], rg);
	if (rq == 0) {
		sweet_drm_log("sweetgl: queue: CMD_PTR %#llx, STATUS_WAIT %#x, BLOCKED_REASON %#x, WAIT_SYNC %#llx for %#llx, "
		    "SCOREBOARDS %#x, REQ_RESOURCE %#x, EXTRACT %#llx, INSERT %#llx, ACTIVE %u, CSG state %u",
		    (unsigned long long)qs[0], (unsigned)qs[1], (unsigned)(qs[1] >> 32), (unsigned long long)qs[2],
		    (unsigned long long)qs[3], (unsigned)qs[4], (unsigned)(qs[4] >> 32), (unsigned long long)qs[5],
		    (unsigned long long)qs[6], (unsigned)qs[7], (unsigned)(qs[7] >> 32));
		uint32_t vm = group_vm[f->group];
		if (vm != 0 && qs[0] >= 128) {
			dump_gva(vm, (qs[0] & ~31ull) - 128, 256, "commands before/at CMD_PTR", 8);
		}
		if (vm != 0 && qs[2] != 0) {
			dump_gva(vm, qs[2] & ~31ull, 32, "sync object waited on", 1);
		}
	} else {
		sweet_drm_log("sweetgl: QUEUE_STATE: %d (a kernel before xnu 0328?)", rq);
	}
	void *pcs[24];
	int n = backtrace(pcs, 24);
	for (int i = 0; i < n; i++) {
		Dl_info di;
		if (dladdr(pcs[i], &di) && di.dli_fname != NULL) {
			const char *b = strrchr(di.dli_fname, '/');
			sweet_drm_log("sweetgl: stack %d: %s+%#lx%s%s", i, b ? b + 1 : di.dli_fname,
			    (unsigned long)((uintptr_t)pcs[i] - (uintptr_t)di.dli_fbase), di.dli_sname ? " " : "",
			    di.dli_sname ? di.dli_sname : "");
		} else {
			sweet_drm_log("sweetgl: stack %d: %p", i, pcs[i]);
		}
	}
	sweetgl_gpu_failed(why);
}

/* 1 if signalled (the queue's sync object reached it, or the group is gone/broken) */
static int
fence_done(const struct fence *f)
{
	if (f->group == 0 || f->group > WP210_GROUPS_MAX || f->queue >= 8 || f->gen != group_gen[f->group]) {
		return 1;
	}
	if (done_seq[f->group][f->queue] >= f->seqno) {
		return 1;
	}
	volatile uint8_t *sp = group_sync[f->group];
	if (sp != NULL) {
		sp += f->queue * group_sync_stride[f->group];
		uint64_t seq = *(volatile uint64_t *)sp;
		if (seq < f->seqno) {
			return 0;       /* a broken group's objects are set past every job (0332): no state check */
		}
		if (seq > done_seq[f->group][f->queue]) {
			done_seq[f->group][f->queue] = seq;
		}
		if (*(volatile uint32_t *)(sp + 8) != 0) {
			gpu_failure(f, 0, "the GPU reported the group broken");
		}
		return 1;
	}
	uint64_t in[2] = { f->group, f->queue }, out[2];
	if (sm_call(SM_SEQNO, in, 2, out, 2) != 0) {
		return 1;
	}
	done_seq[f->group][f->queue] = out[0];
	if (out[0] >= f->seqno) {
		return 1;
	}
	uint64_t s[2] = { 0 };
	if (sm_call(SM_GROUP_STATE, in, 1, s, 2) != 0) {
		return 1;
	}
	if (s[0] & SM_STATE_FATAL_FAULT) {
		gpu_failure(f, 0, "the GPU reported the group broken");
		return 1;               /* a broken queue never completes: its fences count as signalled (with error) */
	}
	return 0;
}

/* 0, or -ETIME at abs_ns (CLOCK_MONOTONIC). Without the lock. */
static int
fence_wait(const struct fence *f, int64_t abs_ns)
{
	int64_t t0 = now_ns();
	while (!fence_done(f)) {
		if (hang_s > 0 && now_ns() - t0 >= (int64_t)hang_s * 1000000000ll) {
			gpu_failure(f, now_ns() - t0, "a GPU job did not finish");
		}
		int64_t left = abs_ns == INT64_MAX ? 1000000000ll : abs_ns - now_ns();
		if (left <= 0) {
			return -ETIME;
		}
		uint64_t ms = (uint64_t)(left + 999999) / 1000000;
		uint64_t in[4] = { f->group, f->queue, f->seqno, ms > 1000 ? 1000 : ms }, out[2];
		int r = sm_call(SM_WAIT, in, 4, out, 2);
		if (r == 0) {
			done_seq[f->group][f->queue] = out[0];
			return 0;
		}
		if (r != -ETIME) {
			return 0;       /* fatal fault: signalled with an error */
		}
	}
	return 0;
}

/* ---------------------------------------------------------------- syncobjs */

struct spoint {
	uint64_t value;
	struct fence f;
};

struct sobj {
	int used;
	int bin_set;                    /* binary: has a fence (signalled or pending) */
	struct fence bin;
	struct spoint *pts;             /* timeline: ascending values */
	uint32_t npts, cap;
	uint64_t base;                  /* timeline: every value <= base is signalled */
};

static struct sobj *objs;               /* index = handle - 1 */
static uint32_t nobjs;

static struct sobj *
sobj_locked(uint32_t h)
{
	return h >= 1 && h <= nobjs && objs[h - 1].used ? &objs[h - 1] : NULL;
}

static void
tl_add_locked(struct sobj *o, uint64_t value, struct fence f)
{
	if (value <= o->base) {
		return;
	}
	if (o->npts == o->cap) {
		o->cap = o->cap ? o->cap * 2 : 16;
		o->pts = realloc(o->pts, o->cap * sizeof(o->pts[0]));
	}
	uint32_t i = o->npts;
	while (i > 0 && o->pts[i - 1].value > value) {
		o->pts[i] = o->pts[i - 1];
		i--;
	}
	if (i > 0 && o->pts[i - 1].value == value) {
		memmove(&o->pts[i], &o->pts[i + 1], (o->npts - i) * sizeof(o->pts[0]));
		o->pts[i - 1].f = f;
		return;
	}
	o->pts[i] = (struct spoint){ .value = value, .f = f };
	o->npts++;
}

/* drop the signalled prefix; returns the payload (highest value with everything up to it signalled) */
static uint64_t
tl_prune_locked(struct sobj *o)
{
	uint32_t n = 0;
	while (n < o->npts && fence_done(&o->pts[n].f)) {
		o->base = o->pts[n].value;
		n++;
	}
	if (n) {
		memmove(o->pts, o->pts + n, (o->npts - n) * sizeof(o->pts[0]));
		o->npts -= n;
	}
	return o->base;
}

/* the fences a wait for (handle, value) needs (value 0: binary); returns how many (<= max) */
static uint32_t
wait_fences_locked(uint32_t h, uint64_t value, struct fence *out, uint32_t max)
{
	struct sobj *o = sobj_locked(h);
	if (o == NULL) {
		return 0;
	}
	if (value == 0) {
		if (o->bin_set && max > 0) {
			out[0] = o->bin;
			return 1;
		}
		return 0;
	}
	tl_prune_locked(o);
	uint32_t n = 0;
	for (uint32_t i = 0; i < o->npts && o->pts[i].value <= value; i++) {
		if (n < max) {
			out[n++] = o->pts[i].f;
		} else {
			out[max - 1] = o->pts[i].f;     /* same queue in order: the last one covers the rest */
		}
	}
	return n;
}

/* the single fence that stands for (handle, value): the last pending one up to value */
static struct fence
last_fence_locked(uint32_t h, uint64_t value)
{
	struct fence f = { 0 };
	struct sobj *o = sobj_locked(h);
	if (o == NULL) {
		return f;
	}
	if (value == 0) {
		return o->bin_set ? o->bin : f;
	}
	tl_prune_locked(o);
	for (uint32_t i = 0; i < o->npts && o->pts[i].value <= value; i++) {
		f = o->pts[i].f;
	}
	return f;
}

static void
signal_locked(uint32_t h, uint64_t value, struct fence f)
{
	struct sobj *o = sobj_locked(h);
	if (o == NULL) {
		return;
	}
	if (value == 0) {
		o->bin = f;
		o->bin_set = 1;
	} else {
		tl_add_locked(o, value, f);
	}
}

int
drmSyncobjCreate(int fd, uint32_t flags, uint32_t *handle)
{
	(void)fd;
	pthread_mutex_lock(&lock);
	uint32_t i = 0;
	while (i < nobjs && objs[i].used) {
		i++;
	}
	if (i == nobjs) {
		uint32_t n = nobjs ? nobjs * 2 : 64;
		objs = realloc(objs, n * sizeof(objs[0]));
		memset(objs + nobjs, 0, (n - nobjs) * sizeof(objs[0]));
		nobjs = n;
	}
	objs[i] = (struct sobj){ .used = 1, .bin_set = (flags & DRM_SYNCOBJ_CREATE_SIGNALED) != 0 };
	*handle = i + 1;
	pthread_mutex_unlock(&lock);
	return 0;
}

int
drmSyncobjDestroy(int fd, uint32_t handle)
{
	(void)fd;
	pthread_mutex_lock(&lock);
	struct sobj *o = sobj_locked(handle);
	if (o != NULL) {
		free(o->pts);
		memset(o, 0, sizeof(*o));
	}
	pthread_mutex_unlock(&lock);
	return o ? 0 : -EINVAL;
}

int
drmSyncobjReset(int fd, const uint32_t *handles, uint32_t count)
{
	(void)fd;
	pthread_mutex_lock(&lock);
	for (uint32_t i = 0; i < count; i++) {
		struct sobj *o = sobj_locked(handles[i]);
		if (o != NULL) {
			o->bin_set = 0;
		}
	}
	pthread_mutex_unlock(&lock);
	return 0;
}

int
drmSyncobjSignal(int fd, const uint32_t *handles, uint32_t count)
{
	(void)fd;
	struct fence s = { 0 };
	pthread_mutex_lock(&lock);
	for (uint32_t i = 0; i < count; i++) {
		signal_locked(handles[i], 0, s);
	}
	pthread_mutex_unlock(&lock);
	return 0;
}

int
drmSyncobjTimelineSignal(int fd, const uint32_t *handles, uint64_t *points, uint32_t count)
{
	(void)fd;
	struct fence s = { 0 };
	pthread_mutex_lock(&lock);
	for (uint32_t i = 0; i < count; i++) {
		signal_locked(handles[i], points[i], s);
	}
	pthread_mutex_unlock(&lock);
	return 0;
}

int
drmSyncobjTransfer(int fd, uint32_t dst, uint64_t dst_point, uint32_t src, uint64_t src_point, uint32_t flags)
{
	(void)fd;
	(void)flags;
	pthread_mutex_lock(&lock);
	int ok = sobj_locked(dst) != NULL && sobj_locked(src) != NULL;
	if (ok) {
		signal_locked(dst, dst_point, last_fence_locked(src, src_point));
	}
	pthread_mutex_unlock(&lock);
	return ok ? 0 : -EINVAL;
}

int
drmSyncobjQuery2(int fd, uint32_t *handles, uint64_t *points, uint32_t count, uint32_t flags)
{
	(void)fd;
	(void)flags;
	pthread_mutex_lock(&lock);
	for (uint32_t i = 0; i < count; i++) {
		struct sobj *o = sobj_locked(handles[i]);
		points[i] = o ? tl_prune_locked(o) : 0;
	}
	pthread_mutex_unlock(&lock);
	return 0;
}

int
drmSyncobjQuery(int fd, uint32_t *handles, uint64_t *points, uint32_t count)
{
	return drmSyncobjQuery2(fd, handles, points, count, 0);
}

static int
wait_common(uint32_t *handles, uint64_t *points, unsigned n, int64_t abs_ns, unsigned flags, uint32_t *first)
{
	int any = !(flags & DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL) && n > 1;
	for (;;) {
		int pending = 0;
		for (unsigned i = 0; i < n; i++) {
			struct fence f[64];
			pthread_mutex_lock(&lock);
			uint32_t nf = wait_fences_locked(handles[i], points ? points[i] : 0, f, 64);
			pthread_mutex_unlock(&lock);
			int done = 1;
			for (uint32_t k = 0; k < nf; k++) {
				if (any) {
					done &= fence_done(&f[k]);
				} else if (fence_wait(&f[k], abs_ns) != 0) {
					return -ETIME;
				}
			}
			if (any && done) {
				if (first) {
					*first = i;
				}
				return 0;
			}
			pending |= !done;
		}
		if (!any || !pending) {
			if (first) {
				*first = 0;
			}
			return 0;
		}
		if (now_ns() >= abs_ns) {
			return -ETIME;
		}
		usleep(200);
	}
}

static int
wait_dbg(uint32_t *handles, uint64_t *points, unsigned n, int64_t abs_ns, unsigned flags, uint32_t *first)
{
	if (!dbg) {
		return wait_common(handles, points, n, abs_ns, flags, first);
	}
	struct fence f[4];
	pthread_mutex_lock(&lock);
	uint32_t nf = n ? wait_fences_locked(handles[0], points ? points[0] : 0, f, 4) : 0;
	pthread_mutex_unlock(&lock);
	int64_t t0 = now_ns();
	int r = wait_common(handles, points, n, abs_ns, flags, first);
	DBG("sweetgl: pan wait %u objs (first %u point %llu: %u fences, last g%u q%u #%llu)%s: %d after %lld us", n,
	    n ? handles[0] : 0, (unsigned long long)(n && points ? points[0] : 0), nf, nf ? f[nf - 1].group : 0,
	    nf ? f[nf - 1].queue : 0, (unsigned long long)(nf ? f[nf - 1].seqno : 0),
	    abs_ns <= t0 ? " (poll)" : "", r, (long long)((now_ns() - t0) / 1000));
	return r;
}

int
drmSyncobjWait(int fd, uint32_t *handles, unsigned num_handles, int64_t timeout_nsec, unsigned flags,
    uint32_t *first_signaled)
{
	(void)fd;
	return wait_dbg(handles, NULL, num_handles, timeout_nsec, flags, first_signaled);
}

int
drmSyncobjTimelineWait(int fd, uint32_t *handles, uint64_t *points, unsigned num_handles, int64_t timeout_nsec,
    unsigned flags, uint32_t *first_signaled)
{
	(void)fd;
	return wait_dbg(handles, points, num_handles, timeout_nsec, flags, first_signaled);
}

int drmSyncobjHandleToFD(int fd, uint32_t h, int *o) { (void)fd; (void)h; (void)o; return -ENOSYS; }
int drmSyncobjFDToHandle(int fd, int o, uint32_t *h) { (void)fd; (void)o; (void)h; return -ENOSYS; }
int drmSyncobjImportSyncFile(int fd, uint32_t h, int s) { (void)fd; (void)h; (void)s; return -ENOSYS; }
int drmSyncobjExportSyncFile(int fd, uint32_t h, int *s) { (void)fd; (void)h; (void)s; return -ENOSYS; }
int
drmPrimeHandleToFD(int fd, uint32_t h, uint32_t f, int *p)
{
	(void)fd;
	(void)f;
	*p = sweet_panthor_handle_fd(h);
	return *p < 0 ? -errno : 0;
}

int
drmPrimeFDToHandle(int fd, int p, uint32_t *h)
{
	(void)fd;
	pthread_mutex_lock(&lock);
	uint32_t handle = 0;
	for (uint32_t i = 0; i < 64; i++) {
		if (primes[i].handle != 0 && primes[i].fd == p) {
			handle = primes[i].handle;
		}
	}
	pthread_mutex_unlock(&lock);
	if (handle == 0) {
		return -EBADF;
	}
	*h = handle;
	return 0;
}

/* ---------------------------------------------------------------- the ioctls */

/* element i of a drm_panthor_obj_array, copied into a zeroed local of size sz */
static void
obj_elem(const struct drm_panthor_obj_array *a, uint32_t i, void *dst, size_t sz)
{
	memset(dst, 0, sz);
	memcpy(dst, (const uint8_t *)(uintptr_t)a->array + (size_t)i * a->stride, a->stride < sz ? a->stride : sz);
}

/* the wait operations of a sync array, done on the CPU (except fences on queue (group, queue): ordered) */
static int
do_waits(const struct drm_panthor_obj_array *syncs, uint32_t group, uint32_t queue)
{
	for (uint32_t i = 0; i < syncs->count; i++) {
		struct drm_panthor_sync_op op;
		obj_elem(syncs, i, &op, sizeof(op));
		if (op.flags & DRM_PANTHOR_SYNC_OP_SIGNAL) {
			continue;
		}
		int tl = (op.flags & DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_MASK) == DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_TIMELINE_SYNCOBJ;
		struct fence f[64];
		pthread_mutex_lock(&lock);
		uint32_t nf = wait_fences_locked(op.handle, tl ? op.timeline_value : 0, f, 64);
		pthread_mutex_unlock(&lock);
		for (uint32_t k = 0; k < nf; k++) {
			if (f[k].group == group && f[k].queue == queue) {
				continue;
			}
			(void)fence_wait(&f[k], INT64_MAX);
		}
	}
	return 0;
}

static void
do_signals(const struct drm_panthor_obj_array *syncs, struct fence f)
{
	pthread_mutex_lock(&lock);
	for (uint32_t i = 0; i < syncs->count; i++) {
		struct drm_panthor_sync_op op;
		obj_elem(syncs, i, &op, sizeof(op));
		if (!(op.flags & DRM_PANTHOR_SYNC_OP_SIGNAL)) {
			continue;
		}
		int tl = (op.flags & DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_MASK) == DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_TIMELINE_SYNCOBJ;
		signal_locked(op.handle, tl ? op.timeline_value : 0, f);
	}
	pthread_mutex_unlock(&lock);
}

static int
dev_query(struct drm_panthor_dev_query *q)
{
	const void *src = NULL;
	size_t sz = 0;
	struct drm_panthor_timestamp_info ts;
	struct drm_panthor_group_priorities_info prio = { .allowed_mask = 0xf };
	switch (q->type) {
	case DRM_PANTHOR_DEV_QUERY_GPU_INFO:
		src = &query.gpu;
		sz = sizeof(query.gpu);
		break;
	case DRM_PANTHOR_DEV_QUERY_CSIF_INFO:
		src = &query.csif;
		sz = sizeof(query.csif);
		break;
	case DRM_PANTHOR_DEV_QUERY_TIMESTAMP_INFO: {
		struct sm_query fresh;
		size_t qs = sizeof(fresh);
		if (IOConnectCallStructMethod(conn, SM_QUERY, NULL, 0, &fresh, &qs) != KERN_SUCCESS) {
			fresh = query;
		}
		ts = (struct drm_panthor_timestamp_info){ .timestamp_frequency = fresh.ts.timestamp_frequency,
			                                  .current_timestamp = fresh.ts.current_timestamp,
			                                  .timestamp_offset = fresh.ts.timestamp_offset };
		src = &ts;
		sz = sizeof(ts);
		break;
	}
	case DRM_PANTHOR_DEV_QUERY_GROUP_PRIORITIES_INFO:
		src = &prio;
		sz = sizeof(prio);
		break;
	default:
		return -EINVAL;
	}
	if (q->pointer == 0) {
		q->size = (uint32_t)sz;
		return 0;
	}
	memset((void *)(uintptr_t)q->pointer, 0, q->size);
	memcpy((void *)(uintptr_t)q->pointer, src, q->size < sz ? q->size : sz);
	return 0;
}

static int
vm_bind(struct drm_panthor_vm_bind *b)
{
	for (uint32_t i = 0; i < b->ops.count; i++) {
		struct drm_panthor_vm_bind_op op;
		obj_elem(&b->ops, i, &op, sizeof(op));
		(void)do_waits(&op.syncs, 0, 0);
		uint32_t type = op.flags & DRM_PANTHOR_VM_BIND_OP_TYPE_MASK;
		int r = 0;
		if (type == DRM_PANTHOR_VM_BIND_OP_TYPE_MAP) {
			uint64_t in[6] = { b->vm_id, op.flags & 7u, op.bo_handle, op.bo_offset, op.va, op.size };
			r = sm_call(SM_VM_BIND, in, 6, NULL, 0);
			pthread_mutex_lock(&lock);
			if (r == 0 && op.bo_handle < nbos) {
				bos[op.bo_handle].va = op.va - op.bo_offset;
			}
			if (r == 0 && dumpmode && op.bo_handle < nbos && (bos[op.bo_handle].flags & DRM_PANTHOR_BO_NO_MMAP) &&
			    ndranges < 8) {
				dranges[ndranges++] = (struct dump_range){ .vm = b->vm_id, .va = op.va, .size = op.size };
			}
			pthread_mutex_unlock(&lock);
		} else if (type == DRM_PANTHOR_VM_BIND_OP_TYPE_UNMAP) {
			uint64_t in[6] = { b->vm_id, SM_BIND_UNMAP, 0, 0, op.va, op.size };
			r = sm_call(SM_VM_BIND, in, 6, NULL, 0);
		}
		DBG("sweetgl: pan VM_BIND vm %u type %#x flags %#x bo %u+%#llx at %#llx size %#llx: %d", b->vm_id, type,
		    op.flags & 0xffffu, op.bo_handle, (unsigned long long)op.bo_offset, (unsigned long long)op.va,
		    (unsigned long long)op.size, r);
		if (r != 0) {
			sweet_drm_log("sweetgl: VM_BIND op %u type %#x va %#llx size %#llx: %d", i, type,
			    (unsigned long long)op.va, (unsigned long long)op.size, r);
			return r;
		}
		struct fence s = { 0 };
		do_signals(&op.syncs, s);
	}
	return 0;
}

static int
group_create(struct drm_panthor_group_create *g)
{
	struct sm_group_create c = {
		.vm_id = g->vm_id, .queue_count = (uint8_t)g->queues.count, .priority = g->priority,
		.max_compute_cores = g->max_compute_cores, .max_fragment_cores = g->max_fragment_cores,
		.max_tiler_cores = g->max_tiler_cores, .compute_core_mask = g->compute_core_mask,
		.fragment_core_mask = g->fragment_core_mask, .tiler_core_mask = g->tiler_core_mask,
	};
	if (g->queues.count == 0 || g->queues.count > 8) {
		return -EINVAL;
	}
	for (uint32_t i = 0; i < g->queues.count; i++) {
		struct drm_panthor_queue_create q;
		obj_elem(&g->queues, i, &q, sizeof(q));
		c.queues[i].priority = q.priority;
		c.queues[i].ringbuf_size = q.ringbuf_size;
	}
	uint64_t h = 0;
	uint32_t n = 1;
	kern_return_t kr = IOConnectCallMethod(conn, SM_GROUP_CREATE, NULL, 0, &c, sizeof(c), &h, &n, NULL, NULL);
	if (kr != KERN_SUCCESS) {
		sweet_drm_log("sweetgl: GROUP_CREATE (%u queues, vm %u): %#x", g->queues.count, g->vm_id, kr);
		return kr == kIOReturnNoResources ? -ENOSPC : -EINVAL;
	}
	g->group_handle = (uint32_t)h;
	group_gone(g->group_handle);    /* a new group on this handle: start its sequence numbers afresh */
	if (g->group_handle <= WP210_GROUPS_MAX) {
		group_vm[g->group_handle] = g->vm_id;
		uint64_t sin[1] = { g->group_handle }, sout[2] = { 0 };
		static int sync_map_logged;
		if (sm_call(SM_GROUP_SYNC_MAP, sin, 1, sout, 2) == 0 && sout[0] != 0 && sout[1] >= 12) {
			group_sync_stride[g->group_handle] = (uint32_t)sout[1];
			group_sync[g->group_handle] = (volatile uint8_t *)(uintptr_t)sout[0];
		} else if (!sync_map_logged++) {
			sweet_drm_log("sweetgl: GROUP_SYNC_MAP not available (a kernel before 0332): fence checks by call");
		}
	}
	DBG("sweetgl: pan GROUP_CREATE vm %u: %u queues (ring %u), prio %u, cores %#llx/%#llx/%#llx max %u/%u/%u: group %u",
	    g->vm_id, g->queues.count, c.queues[0].ringbuf_size, g->priority, (unsigned long long)g->compute_core_mask,
	    (unsigned long long)g->fragment_core_mask, (unsigned long long)g->tiler_core_mask, g->max_compute_cores,
	    g->max_fragment_cores, g->max_tiler_cores, g->group_handle);
	return 0;
}

static void
flush_all_bos(void)
{
	uint64_t bytes = 0;
	uint32_t n = 0;
	pthread_mutex_lock(&lock);
	for (uint32_t h = 0; h < nbos; h++) {
		if (bos[h].map != 0 && bos[h].size != 0) {
			uint64_t in[4] = { h, 0, bos[h].size, 0 };
			if (sm_call(SM_BO_SYNC, in, 4, NULL, 0) == 0) {
				bytes += bos[h].size;
				n++;
			}
		}
	}
	pthread_mutex_unlock(&lock);
	DBG("sweetgl: pan flushed all %u bos (%llu KiB)", n, (unsigned long long)(bytes >> 10));
}

/* log the non-zero 32-byte rows of GPU memory [va, va + size) (at most max rows) */
static void
dump_gva(uint32_t vm, uint64_t va, uint64_t size, const char *what, uint32_t max)
{
	static uint8_t buf[4096];
	uint32_t rows = 0, zero = 0;
	for (uint64_t o = 0; o < size; o += sizeof(buf)) {
		uint64_t n = size - o < sizeof(buf) ? size - o : sizeof(buf);
		uint64_t in[3] = { vm, va + o, n }, out[1] = { 0 };
		uint32_t no = 1;
		size_t bs = n;
		kern_return_t kr = IOConnectCallMethod(conn, SM_DEBUG_READ, in, 3, NULL, 0, out, &no, buf, &bs);
		if (kr != KERN_SUCCESS) {
			sweet_drm_log("sweetgl: dump %s at %#llx: DEBUG_READ %#x (xnu before 0325?)", what,
			    (unsigned long long)(va + o), kr);
			return;
		}
		for (uint64_t r = 0; r + 32 <= n; r += 32) {
			const uint32_t *w = (const uint32_t *)(buf + r);
			if ((w[0] | w[1] | w[2] | w[3] | w[4] | w[5] | w[6] | w[7]) == 0) {
				zero++;
				continue;
			}
			if (rows++ < max) {
				sweet_drm_log("sweetgl: dump %s %#llx: %08x %08x %08x %08x %08x %08x %08x %08x", what,
				    (unsigned long long)(va + o + r), w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
			}
		}
	}
	sweet_drm_log("sweetgl: dump %s [%#llx, +%#llx): %u non-zero rows of 32 bytes%s, %u zero", what,
	    (unsigned long long)va, (unsigned long long)size, rows, rows > max ? " (first shown)" : "", zero);
}

static void
dump_after(const struct fence *f)
{
	(void)fence_wait(f, now_ns() + 2000000000ll);
	uint64_t in[2] = { f->group, f->queue }, out[2] = { 0 };
	(void)sm_call(SM_SEQNO, in, 2, out, 2);
	uint64_t st[2] = { 0 };
	(void)sm_call(SM_GROUP_STATE, in, 1, st, 2);
	sweet_drm_log("sweetgl: dump after job #%llu: completed #%llu, group state %#llx", (unsigned long long)f->seqno,
	    (unsigned long long)out[0], (unsigned long long)st[0]);
	for (uint32_t i = 0; i < ndheaps; i++) {
		const struct dump_heap *h = &dheaps[i];
		dump_gva(h->vm, h->ctx, 64, "heap context", 4);
		dump_gva(h->vm, h->chunk, 0x800, "heap chunk start", 24);
		dump_gva(h->vm, h->chunk + h->chunk_size - 0x1000, 0x1000, "heap chunk top", 40);
	}
	for (uint32_t i = 0; i < ndranges; i++) {
		dump_gva(dranges[i].vm, dranges[i].va, dranges[i].size < 0x800 ? dranges[i].size : 0x800,
		    "geometry buffer", 24);
	}
}

static int
group_submit(struct drm_panthor_group_submit *g)
{
	if (flushall) {
		flush_all_bos();
	}
	for (uint32_t i = 0; i < g->queue_submits.count; i++) {
		struct drm_panthor_queue_submit qs;
		obj_elem(&g->queue_submits, i, &qs, sizeof(qs));
		(void)do_waits(&qs.syncs, g->group_handle, qs.queue_index);
		struct sm_group_submit s = { .group_handle = g->group_handle, .count = 1 };
		s.e[0] = (struct sm_submit_entry){ .queue_index = qs.queue_index, .stream_size = qs.stream_size,
			                           .stream_addr = qs.stream_addr, .latest_flush = qs.latest_flush };
		uint64_t out[8] = { 0 };
		uint32_t n = 8;
		kern_return_t kr = IOConnectCallMethod(conn, SM_GROUP_SUBMIT, NULL, 0, &s, sizeof(s), out, &n, NULL, NULL);
		if (kr != KERN_SUCCESS) {
			sweet_drm_log("sweetgl: GROUP_SUBMIT group %u queue %u (%u bytes at %#llx): %#x", g->group_handle,
			    qs.queue_index, qs.stream_size, (unsigned long long)qs.stream_addr, kr);
			return kr == kIOReturnIOError ? -EIO : -EINVAL;
		}
		struct fence f = { .group = g->group_handle, .queue = qs.queue_index, .seqno = out[0] };
		pthread_mutex_lock(&lock);
		f.gen = group_gen[f.group <= WP210_GROUPS_MAX ? f.group : 0];
		pthread_mutex_unlock(&lock);
		DBG("sweetgl: pan SUBMIT group %u queue %u: %u bytes at %#llx, flush id %u, %u syncs: job #%llu",
		    g->group_handle, qs.queue_index, qs.stream_size, (unsigned long long)qs.stream_addr, qs.latest_flush,
		    qs.syncs.count, (unsigned long long)out[0]);
		do_signals(&qs.syncs, f);
		if (dumpmode) {
			dump_after(&f);
		}
	}
	return 0;
}

int
drmIoctl(int fd, unsigned long request, void *arg)
{
	(void)fd;
	int r = -EINVAL;
	if (conn == 0) {
		errno = ENODEV;
		return -1;
	}
	switch (request) {
	case DRM_IOCTL_PANTHOR_DEV_QUERY:
		r = dev_query(arg);
		break;
	case DRM_IOCTL_PANTHOR_VM_CREATE: {
		struct drm_panthor_vm_create *v = arg;
		uint64_t in[1] = { v->user_va_range }, out[2];
		r = sm_call(SM_VM_CREATE, in, 1, out, 2);
		if (r == 0) {
			v->id = (uint32_t)out[0];
			v->user_va_range = out[1];
		}
		DBG("sweetgl: pan VM_CREATE: %d: vm %u, user range %#llx", r, r == 0 ? v->id : 0,
		    (unsigned long long)v->user_va_range);
		break;
	}
	case DRM_IOCTL_PANTHOR_VM_DESTROY: {
		uint64_t in[1] = { ((struct drm_panthor_vm_destroy *)arg)->id };
		r = sm_call(SM_VM_DESTROY, in, 1, NULL, 0);
		break;
	}
	case DRM_IOCTL_PANTHOR_VM_BIND:
		r = vm_bind(arg);
		break;
	case DRM_IOCTL_PANTHOR_VM_GET_STATE:
		((struct drm_panthor_vm_get_state *)arg)->state = DRM_PANTHOR_VM_STATE_USABLE;
		r = 0;
		break;
	case DRM_IOCTL_PANTHOR_BO_CREATE: {
		struct drm_panthor_bo_create *b = arg;
		/* write-combined for the CPU, as panthor maps bos without DRM_PANTHOR_BO_WB_MMAP (gallium panfrost never
		 * asks for it): no cache flush at submits, no invalidate after GPU writes */
		uint64_t in[2] = { b->size, b->flags | (bo_cached ? 0 : SM_BO_WC) }, out[3];
		r = sm_call(SM_BO_CREATE, in, 2, out, 3);
		bool wc = r == 0 && (out[1] & SM_BO_WC_DONE) != 0;
		if (r == 0) {
			out[1] &= ~SM_BO_WC_DONE;
			b->handle = (uint32_t)out[0];
			b->size = out[1];
			pthread_mutex_lock(&lock);
			bo_set_locked(b->handle, out[2], out[1]);
			bos[b->handle].flags = b->flags;
			bos[b->handle].wc = wc;
			pthread_mutex_unlock(&lock);
		}
		DBG("sweetgl: pan BO_CREATE %#llx flags %#x: %d: bo %u at %#llx%s", (unsigned long long)b->size, b->flags, r,
		    r == 0 ? b->handle : 0, (unsigned long long)(r == 0 ? out[2] : 0), wc ? " (write-combined)" : "");
		break;
	}
	case DRM_IOCTL_PANTHOR_BO_MMAP_OFFSET: {
		struct drm_panthor_bo_mmap_offset *m = arg;
		m->offset = (uint64_t)m->handle << MMAP_SHIFT;
		r = 0;
		break;
	}
	case DRM_IOCTL_PANTHOR_BO_SET_LABEL:
		r = 0;
		break;
	case DRM_IOCTL_PANTHOR_BO_SYNC: {
		struct drm_panthor_bo_sync *s = arg;
		r = 0;
		for (uint32_t i = 0; r == 0 && i < s->ops.count; i++) {
			struct drm_panthor_bo_sync_op op;
			obj_elem(&s->ops, i, &op, sizeof(op));
			uint64_t in[4] = { op.handle, op.offset, op.size, op.type };
			r = sm_call(SM_BO_SYNC, in, 4, NULL, 0);
		}
		break;
	}
	case DRM_IOCTL_PANTHOR_GROUP_CREATE:
		r = group_create(arg);
		break;
	case DRM_IOCTL_PANTHOR_GROUP_DESTROY: {
		uint64_t in[1] = { ((struct drm_panthor_group_destroy *)arg)->group_handle };
		if (in[0] <= WP210_GROUPS_MAX) {
			group_sync[in[0]] = NULL;       /* the kernel keeps the old mapping readable until close */
		}
		r = sm_call(SM_GROUP_DESTROY, in, 1, NULL, 0);
		group_gone((uint32_t)in[0]);
		break;
	}
	case DRM_IOCTL_PANTHOR_GROUP_SUBMIT:
		r = group_submit(arg);
		break;
	case DRM_IOCTL_PANTHOR_GROUP_GET_STATE: {
		struct drm_panthor_group_get_state *s = arg;
		uint64_t in[1] = { s->group_handle }, out[2];
		r = sm_call(SM_GROUP_STATE, in, 1, out, 2);
		if (r == 0) {
			s->state = (uint32_t)out[0];
			s->fatal_queues = (uint32_t)out[1];
		}
		break;
	}
	case DRM_IOCTL_PANTHOR_TILER_HEAP_CREATE: {
		struct drm_panthor_tiler_heap_create *t = arg;
		uint64_t in[5] = { t->vm_id, t->initial_chunk_count, t->chunk_size, t->max_chunks, t->target_in_flight };
		uint64_t out[3];
		r = sm_call(SM_TILER_HEAP_CREATE, in, 5, out, 3);
		if (r == 0) {
			t->handle = (uint32_t)out[0];
			t->tiler_heap_ctx_gpu_va = out[1];
			t->first_heap_chunk_gpu_va = out[2];
			if (ndheaps < 4) {
				dheaps[ndheaps++] = (struct dump_heap){ .vm = t->vm_id, .ctx = out[1], .chunk = out[2],
					                                .chunk_size = t->chunk_size };
			}
			DBG("sweetgl: pan TILER_HEAP_CREATE vm %u: %u x %#x bytes (max %u, %u in flight): heap %u, context %#llx, "
			    "first chunk %#llx", t->vm_id, t->initial_chunk_count, t->chunk_size, t->max_chunks,
			    t->target_in_flight, t->handle, (unsigned long long)out[1], (unsigned long long)out[2]);
		} else {
			sweet_drm_log("sweetgl: TILER_HEAP_CREATE (%u x %u bytes, max %u): %d", t->initial_chunk_count,
			    t->chunk_size, t->max_chunks, r);
		}
		break;
	}
	case DRM_IOCTL_PANTHOR_TILER_HEAP_DESTROY: {
		uint64_t in[1] = { ((struct drm_panthor_tiler_heap_destroy *)arg)->handle };
		r = sm_call(SM_TILER_HEAP_DESTROY, in, 1, NULL, 0);
		break;
	}
	case DRM_IOCTL_GEM_CLOSE: {
		r = drmCloseBufferHandle(fd, ((struct drm_gem_close *)arg)->handle);
		break;
	}
	default:
		sweet_drm_log("sweetgl: unhandled DRM ioctl %#lx", request);
		r = -ENOTTY;
		break;
	}
	if (r < 0) {
		errno = -r;
		return -1;
	}
	return 0;
}

int
drmCloseBufferHandle(int fd, uint32_t handle)
{
	(void)fd;
	uint64_t in[1] = { handle };
	pthread_mutex_lock(&lock);
	if (handle < nbos) {
		bos[handle] = (struct sbo){ 0 };
	}
	pthread_mutex_unlock(&lock);
	return sm_call(SM_BO_CLOSE, in, 1, NULL, 0);
}

int
drmCommandWrite(int fd, unsigned long index, void *data, unsigned long size)
{
	(void)fd;
	(void)index;
	(void)data;
	(void)size;
	return -EINVAL;
}

int
drmCommandWriteRead(int fd, unsigned long index, void *data, unsigned long size)
{
	return drmCommandWrite(fd, index, data, size);
}

drmVersionPtr
drmGetVersion(int fd)
{
	(void)fd;
	drmVersionPtr v = calloc(1, sizeof(*v));
	/* 1.4: timestamp info (1.1), group priorities (1.2), BO_SET_LABEL (1.4); not the user MMIO page (1.5) */
	v->version_major = 1;
	v->version_minor = 4;
	v->name = strdup("panthor");
	v->name_len = 7;
	v->date = strdup("20261211");
	v->date_len = 8;
	v->desc = strdup("SweetMali");
	v->desc_len = 9;
	return v;
}

void
drmFreeVersion(drmVersionPtr v)
{
	if (v != NULL) {
		free(v->name);
		free(v->date);
		free(v->desc);
		free(v);
	}
}

int
drmGetCap(int fd, uint64_t capability, uint64_t *value)
{
	(void)fd;
	switch (capability) {
	case DRM_CAP_SYNCOBJ:
	case DRM_CAP_SYNCOBJ_TIMELINE:
		*value = 1;
		return 0;
	default:
		*value = 0;
		return -EINVAL;
	}
}

int
drmOpenWithType(const char *name, const char *busid, int type)
{
	(void)name;
	(void)busid;
	(void)type;
	return sweet_panthor_open();
}
