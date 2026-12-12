/*
 * User side of the SweetMali service (xnu iokit/Kernel/arm/SweetMali.cpp): selectors and structures.
 * The structures follow Linux drm/panthor (include/uapi/drm/panthor_drm.h).
 */
#ifndef SWEETMALI_H
#define SWEETMALI_H

#include <stdint.h>

enum {
	SM_QUERY = 0,           /* struct out: struct sm_query */
	SM_VM_CREATE = 1,       /* in: user_va_range                 out: vm id, user_va_range */
	SM_VM_DESTROY = 2,      /* in: vm id */
	SM_VM_BIND = 3,         /* in: vm id, flags, bo, bo offset, va, size */
	SM_BO_CREATE = 4,       /* in: size, flags                   out: handle, size, user address */
	SM_BO_CLOSE = 5,        /* in: handle */
	SM_GROUP_CREATE = 6,    /* struct in: struct sm_group_create  out: group handle */
	SM_GROUP_DESTROY = 7,   /* in: group */
	SM_GROUP_SUBMIT = 8,    /* struct in: struct sm_group_submit  out: sequence number per entry (8 outputs) */
	SM_GROUP_STATE = 9,     /* in: group                         out: state flags, fatal queues */
	SM_WAIT = 10,           /* in: group, queue, seqno, timeout ms  out: completed seqno, sync status */
	SM_BO_SYNC = 11,        /* in: handle, offset, size, op (0 clean, 1 clean + invalidate) */
	SM_SEQNO = 12,          /* in: group, queue                  out: completed, submitted */
	SM_TILER_HEAP_CREATE = 13,      /* in: vm id, initial chunks, chunk size, max chunks, target in flight
	                                 * out: heap handle, heap context GPU VA, first chunk GPU VA (xnu 0323) */
	SM_TILER_HEAP_DESTROY = 14,     /* in: heap handle (xnu 0323) */
	SM_DEBUG_READ = 15,             /* in: vm id, GPU VA, size (<= 4096); struct out: the memory; out: bytes mapped
	                                 * (xnu 0325) */
	SM_BO_IMPORT = 16,              /* in: IOSurface id; out: handle, size (xnu 0327) */
	SM_GROUP_SYNC_MAP = 18,         /* in: group; out: user address of its sync objects (read-only, uncached),
	                                 * bytes per queue (xnu 0332) */
	SM_QUEUE_STATE = 17,            /* in: group, queue; out: CMD_PTR, STATUS_WAIT | BLOCKED_REASON << 32,
	                                 * WAIT_SYNC_POINTER, WAIT_SYNC_VALUE, SCOREBOARDS | REQ_RESOURCE << 32,
	                                 * EXTRACT, INSERT, ACTIVE | CSG state << 32 (xnu 0328; also logged) */
};

#define SM_BIND_READONLY        (1u << 0)
#define SM_BIND_NOEXEC          (1u << 1)
#define SM_BIND_UNCACHED        (1u << 2)
#define SM_BIND_MAP             (0u << 28)
#define SM_BIND_UNMAP           (1u << 28)
#define SM_STATE_TIMEDOUT       1u
#define SM_STATE_FATAL_FAULT    2u

struct sm_gpu_info {
	uint32_t gpu_id, gpu_rev, csf_id, l2_features, tiler_features, mem_features, mmu_features, thread_features;
	uint32_t max_threads, thread_max_workgroup_size, thread_max_barrier_size, coherency_features;
	uint32_t texture_features[4];
	uint32_t as_present, selected_coherency;
	uint64_t shader_present, l2_present, tiler_present;
	uint32_t core_features, pad;
	uint64_t gpu_features;
};

struct sm_csif_info {
	uint32_t csg_slot_count, cs_slot_count, cs_reg_count, scoreboard_slot_count, unpreserved_cs_reg_count, pad;
};

struct sm_timestamp_info {
	uint64_t timestamp_frequency, current_timestamp, timestamp_offset;
};

struct sm_query {
	struct sm_gpu_info gpu;
	struct sm_csif_info csif;
	struct sm_timestamp_info ts;
};

struct sm_group_create {
	uint32_t vm_id;
	uint8_t queue_count, priority, max_compute_cores, max_fragment_cores;
	uint8_t max_tiler_cores, pad[3];
	uint64_t compute_core_mask, fragment_core_mask, tiler_core_mask;
	struct {
		uint8_t priority, pad[3];
		uint32_t ringbuf_size;
	} queues[8];
};

struct sm_submit_entry {
	uint32_t queue_index, stream_size;
	uint64_t stream_addr;
	uint32_t latest_flush, pad;
};

struct sm_group_submit {
	uint32_t group_handle, count;
	struct sm_submit_entry e[8];
};

#endif

/* BO_CREATE flag (xnu 0330): write-combined for the CPU, no cache maintenance; the returned size has bit 63 set
 * when the kernel did it */
#define SM_BO_WC        (1u << 8)
#define SM_BO_WC_DONE   (1ull << 63)
