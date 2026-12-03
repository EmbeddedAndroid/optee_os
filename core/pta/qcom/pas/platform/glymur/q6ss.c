// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/qcom/chipinfo/chipinfo.h>
#include <drivers/qcom_qdsp6ss.h>
#include <io.h>
#include <trace.h>

#include "pas_q6ss.h"
#include "q6ss.h"

void q6ss_set_boot_addr(vaddr_t q6ss, paddr_t addr)
{
	io_write32(q6ss + QDSP6SS_RST_EVB, QDSP6SS_EVB_ADDR(addr));
	dsb();
}

/*
 * The DSP device tree images of Glymur and Mahua select on the chip family,
 * which SMEM reports from socinfo format 0.12 on.
 */
TEE_Result q6ss_set_dtb_params(vaddr_t q6ss, paddr_t dtb, size_t dtb_size)
{
	enum chipinfo_family family = chipinfo_get_chip_family();

	if (family == CHIPINFO_FAMILY_UNKNOWN)
		family = CHIPINFO_FAMILY_GLYMUR;
	else if (family != CHIPINFO_FAMILY_GLYMUR &&
		 family != CHIPINFO_FAMILY_MAHUA)
		IMSG("Chip family %u, expected %u or %u", family,
		     CHIPINFO_FAMILY_GLYMUR, CHIPINFO_FAMILY_MAHUA);

	return pas_q6ss_set_dtb_params(q6ss, dtb, dtb_size, family);
}

static void q6ss_release(vaddr_t q6ss)
{
	io_write32(q6ss + QDSP6SS_RET_CFG, 0);
	qcom_qdsp6ss_core_start(q6ss);
}

TEE_Result q6ss_boot(vaddr_t q6ss)
{
	q6ss_release(q6ss);

	return qcom_qdsp6ss_boot_fsm(q6ss, QDSP6SS_BOOT_FSM_TIMEOUT_US);
}

TEE_Result q6ss_boot_break(vaddr_t q6ss)
{
	q6ss_release(q6ss);

	return qcom_qdsp6ss_boot_fsm_break(q6ss, QDSP6SS_BOOT_FSM_TIMEOUT_US);
}
