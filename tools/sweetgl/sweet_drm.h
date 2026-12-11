/* tools/sweetgl: msm DRM emulation (sweet_drm.c) and its log. */
#ifndef SWEET_DRM_H
#define SWEET_DRM_H

#include <stdint.h>

/* A "DRM fd" for fd_device_new (dup of /dev/null), or -1 without SweetGPU. */
int sweet_drm_open(void);

/* The kernel's mapping of the bo behind an msm mmap offset (MAP_FAILED if none). */
void *sweet_drm_bo_map(int fd, uint64_t offset);

/* A GEM handle for an IOSurface's memory: 0 or -errno. */
int sweet_drm_import_iosurface(uint32_t surface_id, uint64_t map, uint32_t *handle, uint64_t *size);

/* panfrost build (sweet_panthor.c): an fd standing for a bo's dma-buf, for resource_from_handle (-1 on error) */
int sweet_panthor_handle_fd(uint32_t handle);
int sweet_panthor_open(void);
int sweet_panthor_import_iosurface(uint32_t surface_id, uint64_t map, uint32_t *handle, uint64_t *size);

/* printf-style line to the kernel log (writes to /dev/null are teed there). */
void sweet_drm_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* softpipe build (sweet_sw.c): a sw_winsys whose display targets wrap IOSurface memory */
struct sw_winsys;
struct sw_winsys *sweet_sw_winsys_create(void);

#endif
