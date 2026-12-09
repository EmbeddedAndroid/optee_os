// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <config.h>
#include <drivers/qcom/chipinfo.h>
#include <drivers/qcom/platforminfo.h>
#include <drivers/qcom_qdsp6ss.h>
#include <io.h>
#include <trace.h>
#include <util.h>

#include "pas_q6ss.h"

TEE_Result pas_q6ss_set_dtb_params(vaddr_t q6ss, paddr_t dtb, size_t dtb_size,
				   uint32_t family)
{
	enum chipinfo_id id = chipinfo_get_chip_id();
	uint32_t ver = chipinfo_get_chip_version();
	uint32_t chip_ver = 0;
	uint32_t plat_ver = 0;
	uint32_t plat = 0;

	if (id == CHIPINFO_ID_UNKNOWN) {
		EMSG("Chip ID unknown");
		return TEE_ERROR_BAD_STATE;
	}

	chip_ver = SHIFT_U32((ver >> 16) & 0xff, 8) | (ver & 0xff);
	/* Platform type, subtype and major.minor version, one byte each */
	if (IS_ENABLED(CFG_QCOM_PLATFORMINFO)) {
		plat_ver = platforminfo_get_platform_version();
		plat = SHIFT_U32(platforminfo_get_platform_type() & 0xff, 24) |
		       SHIFT_U32(platforminfo_get_platform_subtype() & 0xff,
				 16) |
		       SHIFT_U32((plat_ver >> 16) & 0xff, 8) | (plat_ver & 0xff);
	}

	io_write32(q6ss + QDSP6SS_BOOT_PARAMS(0), (uint32_t)dtb);
	io_write32(q6ss + QDSP6SS_BOOT_PARAMS(1), (uint64_t)dtb >> 32);
	io_write32(q6ss + QDSP6SS_BOOT_PARAMS(2),
		   SHIFT_U32(family & 0xffff, 16) | (id & 0xffff));
	io_write32(q6ss + QDSP6SS_BOOT_PARAMS(3), chip_ver);
	io_write32(q6ss + QDSP6SS_BOOT_PARAMS(4), plat);
	io_write32(q6ss + QDSP6SS_BOOT_PARAMS(5), dtb_size);
	dsb();

	DMSG("DSP DTB %#"PRIxPA" size %zu family %"PRIu32" chip %"PRIu32
	     " v%#"PRIx32" platform %#"PRIx32, dtb, dtb_size, family,
	     (uint32_t)id, chip_ver, plat);

	return TEE_SUCCESS;
}
