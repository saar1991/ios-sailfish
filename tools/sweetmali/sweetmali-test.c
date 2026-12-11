/*
 * sweetmali-test: drives the WP210's Mali-G610 through the SweetMali service (xnu 0322), as a user-space driver
 * would: query, a VM, a buffer object bound in it, a group with one queue, command streams submitted through
 * Panthor-style call wrappers, waits on the queue's sync object. The bo is cached in the GPU's L2 (as Mesa's are), so
 * the streams end with a FLUSH_CACHE2 clean before the CPU reads what they wrote.
 *
 *   sweetmali-test          query + store test + 1000-job timing + SYNC_ADD32 test
 *   sweetmali-test fault    the same, then a stream that stores to an unmapped address (must fault cleanly)
 */
#include <errno.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <IOKit/IOKitLib.h>

#include "sweetmali.h"

#define VA_BO           0x100000ull     /* the test buffer's GPU address */
#define BO_SIZE         0x10000ull
#define OFF_RESULT      0x1000u         /* results inside the buffer */
#define OFF_STREAM2     0x2000u         /* second stream */
#define OFF_STREAM3     0x3000u         /* fault stream */
#define VA_UNMAPPED     0x7000000ull

static io_connect_t conn;

/* CS instructions (Mesa genxml v10.xml) */
static uint64_t
move48(unsigned d, uint64_t v)
{
	return (1ull << 56) | (uint64_t)d << 48 | (v & 0xffffffffffffull);
}

static uint64_t
move32(unsigned d, uint32_t v)
{
	return (2ull << 56) | (uint64_t)d << 48 | v;
}

static uint64_t
wait_all(void)
{
	return (3ull << 56) | (0xffull << 16);
}

static uint64_t
store(unsigned base, unsigned addr, unsigned mask, int16_t off)
{
	return (21ull << 56) | (uint64_t)base << 48 | (uint64_t)addr << 40 | (uint64_t)(mask & 0xffff) << 16 | (uint16_t)off;
}

/* FLUSH_CACHE2: clean the L2 and the load/store cache (flush id register zr = 0: unconditional), signal slot 0 */
static uint64_t
flush_clean(unsigned zr)
{
	return (36ull << 56) | (uint64_t)zr << 40 | 0x11;
}

static uint64_t
wait_slot0(void)
{
	return (3ull << 56) | (1ull << 16);
}

static uint64_t
sync_add32(unsigned data, unsigned addr)
{
	return (37ull << 56) | (uint64_t)addr << 40 | (uint64_t)data << 32;
}

static double
us_since(uint64_t t0)
{
	static mach_timebase_info_data_t tb;
	if (tb.denom == 0) {
		mach_timebase_info(&tb);
	}
	return (double)(mach_absolute_time() - t0) * tb.numer / tb.denom / 1000.0;
}

static kern_return_t
call(uint32_t sel, const uint64_t *in, uint32_t nin, uint64_t *out, uint32_t nout)
{
	uint32_t n = nout;
	kern_return_t kr = IOConnectCallScalarMethod(conn, sel, in, nin, out, out ? &n : NULL);
	return kr;
}

static int
submit_wait(uint32_t group, uint64_t addr, uint32_t size, uint32_t timeout_ms, uint64_t *seq, uint64_t *done,
    uint64_t *status, double *us)
{
	struct sm_group_submit s = { .group_handle = group, .count = 1 };
	s.e[0] = (struct sm_submit_entry){ .queue_index = 0, .stream_size = size, .stream_addr = addr };
	uint64_t out[8] = {0};
	uint32_t nout = 8;
	uint64_t t0 = mach_absolute_time();
	kern_return_t kr = IOConnectCallMethod(conn, SM_GROUP_SUBMIT, NULL, 0, &s, sizeof(s), out, &nout, NULL, NULL);
	if (kr != KERN_SUCCESS) {
		printf("submit: %#x\n", kr);
		return -1;
	}
	*seq = out[0];
	uint64_t in[4] = { group, 0, *seq, timeout_ms }, w[2] = {0};
	kr = call(SM_WAIT, in, 4, w, 2);
	if (us != NULL) {
		*us = us_since(t0);
	}
	*done = w[0];
	*status = w[1];
	return kr == KERN_SUCCESS ? 0 : (int)kr;
}

int
main(int argc, char **argv)
{
	int fault = argc > 1 && strcmp(argv[1], "fault") == 0;
	io_service_t svc = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("SweetMali"));
	if (svc == 0 || IOServiceOpen(svc, mach_task_self(), 0, &conn) != KERN_SUCCESS) {
		printf("no SweetMali service\n");
		return 1;
	}
	struct sm_query q;
	size_t qs = sizeof(q);
	uint64_t t0 = mach_absolute_time();
	kern_return_t kr = IOConnectCallStructMethod(conn, SM_QUERY, NULL, 0, &q, &qs);
	if (kr != KERN_SUCCESS) {
		printf("query: %#x (is /var/mobile/gpu/mali_csffw.bin there?)\n", kr);
		return 1;
	}
	printf("GPU up/query in %.0f us: GPU_ID %#x (arch %u.%u), CSF_ID %#x, shaders %#llx, L2 %#llx, tiler %#llx, AS %#x, "
	    "MMU %#x, %u threads\n", us_since(t0), q.gpu.gpu_id, q.gpu.gpu_id >> 28, (q.gpu.gpu_id >> 24) & 15, q.gpu.csf_id,
	    (unsigned long long)q.gpu.shader_present, (unsigned long long)q.gpu.l2_present,
	    (unsigned long long)q.gpu.tiler_present, q.gpu.as_present, q.gpu.mmu_features, q.gpu.max_threads);
	printf("CSIF: %u groups, %u streams, %u registers, %u scoreboards; timestamp %llu at %llu Hz\n",
	    q.csif.csg_slot_count, q.csif.cs_slot_count, q.csif.cs_reg_count, q.csif.scoreboard_slot_count,
	    (unsigned long long)q.ts.current_timestamp, (unsigned long long)q.ts.timestamp_frequency);

	uint64_t in[6], out[3];
	in[0] = 0;
	if ((kr = call(SM_VM_CREATE, in, 1, out, 2)) != KERN_SUCCESS) {
		printf("vm create: %#x\n", kr);
		return 1;
	}
	uint64_t vm = out[0];
	printf("VM %llu (address space %llu), user range %#llx\n", vm, vm, out[1]);
	in[0] = BO_SIZE;
	in[1] = 0;
	if ((kr = call(SM_BO_CREATE, in, 2, out, 3)) != KERN_SUCCESS) {
		printf("bo create: %#x\n", kr);
		return 1;
	}
	uint64_t bo = out[0];
	uint8_t *map = (uint8_t *)(uintptr_t)out[2];
	printf("bo %llu: %#llx bytes at %p\n", bo, out[1], (void *)map);
	uint64_t bind[6] = { vm, SM_BIND_MAP | SM_BIND_NOEXEC, bo, 0, VA_BO, BO_SIZE };
	if ((kr = call(SM_VM_BIND, bind, 6, NULL, 0)) != KERN_SUCCESS) {
		printf("vm bind: %#x\n", kr);
		return 1;
	}
	struct sm_group_create gc = { .vm_id = (uint32_t)vm, .queue_count = 1, .priority = 1 };
	gc.compute_core_mask = gc.fragment_core_mask = q.gpu.shader_present;
	gc.tiler_core_mask = q.gpu.tiler_present;
	gc.max_compute_cores = gc.max_fragment_cores = (uint8_t)__builtin_popcountll(q.gpu.shader_present);
	gc.max_tiler_cores = 1;
	gc.queues[0].priority = 1;
	gc.queues[0].ringbuf_size = 0x10000;
	uint64_t group = 0;
	uint32_t n1 = 1;
	t0 = mach_absolute_time();
	kr = IOConnectCallMethod(conn, SM_GROUP_CREATE, NULL, 0, &gc, sizeof(gc), &group, &n1, NULL, NULL);
	if (kr != KERN_SUCCESS) {
		printf("group create: %#x\n", kr);
		return 1;
	}
	printf("group %llu created in %.0f us\n", group, us_since(t0));

	/* 1: two words through STORE_MULTIPLE */
	uint64_t *cs = (uint64_t *)map;
	volatile uint32_t *res = (volatile uint32_t *)(map + OFF_RESULT);
	res[0] = res[1] = 0xdeaddead;
	res[16] = 0;
	unsigned n = 0;
	cs[n++] = move48(2, VA_BO + OFF_RESULT);
	cs[n++] = move32(4, 0xcafe1234);
	cs[n++] = move32(5, 0x600df00d);
	cs[n++] = store(4, 2, 0x3, 0);
	cs[n++] = wait_all();
	cs[n++] = move32(6, 0);                 /* the GPU's L2 caches this bo: write it back for the CPU */
	cs[n++] = flush_clean(6);
	cs[n++] = wait_slot0();
	uint64_t seq, done, status;
	double us;
	int e = submit_wait((uint32_t)group, VA_BO, n * 8, 1000, &seq, &done, &status, &us);
	uint64_t sync[4] = { bo, OFF_RESULT, 0x100, 1 };
	(void)call(SM_BO_SYNC, sync, 4, NULL, 0);
	printf("job %llu: %s (completed %llu, status %#llx) in %.0f us: result %#x %#x (want 0xcafe1234 0x600df00d) %s\n",
	    seq, e ? "WAIT FAILED" : "done", done, status, us, res[0], res[1],
	    res[0] == 0xcafe1234 && res[1] == 0x600df00d ? "OK" : "WRONG");
	if (e != 0 || res[0] != 0xcafe1234) {
		uint64_t gs[2] = {0};
		(void)call(SM_GROUP_STATE, &group, 1, gs, 2);
		printf("group state %#llx, fatal queues %#llx\n", gs[0], gs[1]);
		return 2;
	}

	/* 2: 1000 jobs, each submitted and waited for */
	double total = 0, worst = 0;
	int bad = 0;
	for (int i = 0; i < 1000; i++) {
		if (submit_wait((uint32_t)group, VA_BO, n * 8, 1000, &seq, &done, &status, &us) != 0) {
			bad++;
			break;
		}
		total += us;
		worst = us > worst ? us : worst;
	}
	printf("1000 jobs: %s, average %.1f us submit-to-done, worst %.0f us, last seq %llu\n", bad ? "FAILED" : "ok",
	    total / 1000, worst, seq);

	/* 3: SYNC_ADD32 on a word the CPU then reads */
	uint64_t *cs2 = (uint64_t *)(map + OFF_STREAM2);
	n = 0;
	cs2[n++] = move48(8, VA_BO + OFF_RESULT + 0x40);
	cs2[n++] = move32(10, 5);
	cs2[n++] = sync_add32(10, 8);
	cs2[n++] = wait_all();
	cs2[n++] = move32(6, 0);
	cs2[n++] = flush_clean(6);
	cs2[n++] = wait_slot0();
	e = submit_wait((uint32_t)group, VA_BO + OFF_STREAM2, n * 8, 1000, &seq, &done, &status, &us);
	(void)call(SM_BO_SYNC, sync, 4, NULL, 0);
	printf("job %llu (SYNC_ADD32 +5): %s in %.0f us, word %u (want 5) %s\n", seq, e ? "WAIT FAILED" : "done", us,
	    res[16], res[16] == 5 ? "OK" : "WRONG");

	if (fault) {
		uint64_t *cs3 = (uint64_t *)(map + OFF_STREAM3);
		n = 0;
		cs3[n++] = move48(2, VA_UNMAPPED);
		cs3[n++] = move32(4, 0x12345678);
		cs3[n++] = store(4, 2, 0x1, 0);
		cs3[n++] = wait_all();
		e = submit_wait((uint32_t)group, VA_BO + OFF_STREAM3, n * 8, 2000, &seq, &done, &status, &us);
		uint64_t gs[2] = {0};
		(void)call(SM_GROUP_STATE, &group, 1, gs, 2);
		printf("fault job %llu: wait %#x after %.0f us (completed %llu, status %#llx); group state %#llx, fatal queues "
		    "%#llx (want a fault, not a hang)\n", seq, e, us, done, status, gs[0], gs[1]);
	}

	t0 = mach_absolute_time();
	(void)call(SM_GROUP_DESTROY, &group, 1, NULL, 0);
	(void)call(SM_BO_CLOSE, &bo, 1, NULL, 0);
	kr = call(SM_VM_DESTROY, &vm, 1, NULL, 0);
	printf("cleanup in %.0f us (vm destroy %#x)\n", us_since(t0), kr);
	IOServiceClose(conn);
	return 0;
}
