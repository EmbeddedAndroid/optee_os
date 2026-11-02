// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/qcom_qdsp6ss.h>
#include <io.h>

#include "q6ss.h"

void q6ss_set_boot_addr(vaddr_t q6ss, paddr_t addr)
{
	io_write32(q6ss + QDSP6SS_RST_EVB, QDSP6SS_EVB_ADDR(addr));
	dsb();
}

static void q6ss_release(vaddr_t q6ss)
{
	io_write32(q6ss + QDSP6SS_DBG_CFG, 0);
	io_write32(q6ss + QDSP6SS_RET_CFG, 0);
	qcom_qdsp6ss_core_start(q6ss);
}

TEE_Result q6ss_boot(vaddr_t q6ss)
{
	q6ss_release(q6ss);

	return qcom_qdsp6ss_boot_fsm(q6ss, QDSP6SS_BOOT_FSM_TIMEOUT_US);
}

TEE_Result q6ss_boot_to_break(vaddr_t q6ss)
{
	q6ss_release(q6ss);

	return qcom_qdsp6ss_boot_fsm_break(q6ss, QDSP6SS_BOOT_FSM_TIMEOUT_US);
}

void q6ss_reset_retention(vaddr_t q6ss)
{
	io_write32(q6ss + QDSP6SS_RET_CFG, QDSP6SS_RET_CFG_RET_ARES_ENA |
		   QDSP6SS_RET_CFG_NRET_ARES_ENA);
}
