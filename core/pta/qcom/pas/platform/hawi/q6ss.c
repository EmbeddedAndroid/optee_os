// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/qcom/chipinfo.h>
#include <drivers/qcom/platforminfo.h>
#include <drivers/qcom_qdsp6ss.h>
#include <io.h>
#include <kernel/delay.h>
#include <trace.h>
#include <util.h>

#include "q6ss.h"

#define QDSP6SS_DBG_CFG			0x18
#define QDSP6SS_RET_CFG			0x1c
#define QDSP6SS_BOOT_PARAMS(n)		(0x60 + 4 * (n))
#define QDSP6SS_BOOT_AUTO_BREAK_EN	0x410
#define QDSP6SS_BOOT_RESUME_CMD		0x414

#define BOOT_STATUS_DONE		BIT(0)
#define BOOT_STATUS_AUTO_BREAK		BIT(31)

/* Settling time for the staggering logic of a previous power up */
#define BOOT_STAGGER_SETTLE_US		20

TEE_Result q6ss_set_dtb_params(vaddr_t q6ss, paddr_t dtb, size_t dtb_size)
{
	enum chipinfo_family family = chipinfo_get_chip_family();
	enum chipinfo_id id = chipinfo_get_chip_id();
	uint32_t ver = chipinfo_get_chip_version();
	struct platforminfo plat = { };
	TEE_Result res = TEE_SUCCESS;
	uint32_t chip_ver = 0;
	uint32_t plat_ver = 0;

	if (id == CHIPINFO_ID_UNKNOWN) {
		EMSG("Chip ID unknown");
		return TEE_ERROR_BAD_STATE;
	}

	res = platforminfo_get_info(&plat);
	if (res)
		return res;

	chip_ver = SHIFT_U32((ver >> 16) & 0xff, 8) | (ver & 0xff);
	plat_ver = SHIFT_U32((plat.version >> 16) & 0xff, 8) |
		   (plat.version & 0xff);

	io_write32(q6ss + QDSP6SS_BOOT_PARAMS(0), (uint32_t)dtb);
	io_write32(q6ss + QDSP6SS_BOOT_PARAMS(1), (uint64_t)dtb >> 32);
	io_write32(q6ss + QDSP6SS_BOOT_PARAMS(2),
		   SHIFT_U32(family, 16) | (id & 0xffff));
	io_write32(q6ss + QDSP6SS_BOOT_PARAMS(3), chip_ver);
	io_write32(q6ss + QDSP6SS_BOOT_PARAMS(4),
		   SHIFT_U32(plat.type & 0xff, 24) |
		   SHIFT_U32(plat.subtype & 0xff, 16) | plat_ver);
	io_write32(q6ss + QDSP6SS_BOOT_PARAMS(5), dtb_size);
	dsb();

	DMSG("DSP DTB %#"PRIxPA" size %zu chip %"PRIu32" family %"PRIu32
	     " v%#"PRIx32" platform %"PRIu32".%"PRIu32" v%#"PRIx32, dtb,
	     dtb_size, (uint32_t)id, (uint32_t)family, chip_ver, plat.type,
	     plat.subtype, plat_ver);

	return TEE_SUCCESS;
}

static TEE_Result boot_fsm_wait(vaddr_t q6ss, uint32_t status)
{
	uint32_t val = 0;

	if (IO_READ32_POLL_TIMEOUT(q6ss + QDSP6SS_BOOT_STATUS, val,
				   val & status, 5,
				   QDSP6SS_BOOT_FSM_TIMEOUT_US)) {
		EMSG("QDSP6 boot FSM timed out, status %#"PRIx32, val);
		return TEE_ERROR_TIMEOUT;
	}
	DMSG("QDSP6 boot FSM status %#"PRIx32, val);

	return TEE_SUCCESS;
}

TEE_Result q6ss_boot_to_break(vaddr_t q6ss)
{
	/* Power on reset value, which the boot FSM sequence starts from */
	io_write32(q6ss + QDSP6SS_DBG_CFG, 0);
	io_write32(q6ss + QDSP6SS_RET_CFG, 0);
	qcom_qdsp6ss_core_start(q6ss);
	udelay(BOOT_STAGGER_SETTLE_US);
	/* Software resume only: the core waits for its clock setup */
	io_write32(q6ss + QDSP6SS_BOOT_AUTO_BREAK_EN, BIT(0));
	io_write32(q6ss + QDSP6SS_BOOT_CMD, BIT(0));

	return boot_fsm_wait(q6ss, BOOT_STATUS_AUTO_BREAK);
}

TEE_Result q6ss_boot_resume(vaddr_t q6ss)
{
	io_write32(q6ss + QDSP6SS_BOOT_RESUME_CMD, BIT(0));

	return boot_fsm_wait(q6ss, BOOT_STATUS_DONE);
}
