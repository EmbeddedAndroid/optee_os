/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */
#ifndef __KERNEL_DEVICE_PERMISSIONS_H
#define __KERNEL_DEVICE_PERMISSIONS_H

#include <mm/mobj.h>
#include <tee_api_defines.h>
#include <tee_api_types.h>
#include <types_ext.h>

/*
 * Grants held at once, all devices together. Two video streams take about
 * 70: per stream 4 to 8 decoded frames, each also granted to the display,
 * plus the codec's bitstream and internal buffers.
 */
#define DEVPERM_MAX_GRANTS	256

/*
 * What lets a device reach memory on a platform, behind the device
 * permissions PTA. The PTA checks the buffer (lent, use case, permission)
 * and keeps the grants; the backend knows the devices and maps.
 *
 * @get_device: resolve the DT node path @path to a device ID, the widest
 *	permissions it may get (PTA_DEVPERM_*), the protected memory use
 *	cases it may get and those of them in which it only reads, masks of
 *	BIT(enum mobj_use_case)
 * @allow: optional; asked before each map whether the device may get a
 *	buffer of use case @uc now
 * @map: map [@pa, @pa + @size) for the device with @perm at a device
 *	address of the backend's choice; all or nothing, except that after
 *	TEE_ERROR_TARGET_DEAD the device may still reach the range
 * @unmap: undo a map; on error the device may still reach the range
 * @info: faults of the device since the last call, the last one's
 *	syndrome and device address
 */
struct devperm_backend {
	TEE_Result (*get_device)(const char *path, uint32_t *dev,
				 uint32_t *perm, uint32_t *use_cases,
				 uint32_t *read_use_cases);
	TEE_Result (*allow)(uint32_t dev, enum mobj_use_case uc);
	TEE_Result (*map)(uint32_t dev, paddr_t pa, size_t size, uint32_t perm,
			  uint64_t *dev_addr);
	TEE_Result (*unmap)(uint32_t dev, uint64_t dev_addr, size_t size);
	TEE_Result (*info)(uint32_t dev, uint32_t *faults, uint32_t *syndrome,
			   uint64_t *addr);
};

/*
 * Policy for one protected device, keyed by the path of its DT node: the
 * widest permissions (PTA_DEVPERM_*) and the protected memory use cases,
 * a mask of BIT(enum mobj_use_case). Not a hardware fact, so not in the DT.
 * @read_use_cases: those of the use cases in which the device gets buffers
 *	read-only, whatever it asks for
 * @allow: optional, see struct devperm_backend
 */
struct plat_devperm_policy {
	const char *path;
	uint32_t perm;
	uint32_t use_cases;
	uint32_t read_use_cases;
	TEE_Result (*allow)(enum mobj_use_case uc);
};

/* The platform's policy table, for backends that need one */
const struct plat_devperm_policy *plat_devperm_policy(size_t *count);

#ifdef CFG_DEVICE_PERMISSIONS_PTA
TEE_Result devperm_register_backend(const struct devperm_backend *be);
/* The PTA's commands without the session, for tests */
TEE_Result devperm_invoke(uint32_t cmd, uint32_t ptypes,
			  TEE_Param params[TEE_NUM_PARAMS]);
#else
static inline TEE_Result
devperm_register_backend(const struct devperm_backend *be __unused)
{
	return TEE_ERROR_NOT_SUPPORTED;
}
#endif

#endif /* __KERNEL_DEVICE_PERMISSIONS_H */
