// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/clk_qcom.h>
#include <drivers/qcom/chipinfo/chipinfo.h>
#include <drivers/qcom_qdsp6ss.h>
#include <io.h>
#include <platform_config.h>
#include <util.h>

#include "pas_q6ss.h"
#include "q6ss.h"

/* Clocks set up or core started, and the subsystem not reset since */
static bool needs_reset[QCOM_CLKS_MAX];

vaddr_t q6ss_base(struct qcom_pas_data *data)
{
	vaddr_t base = io_pa_or_va(&data->base, data->size);

	if (!base)
		return 0;

	switch (data->clk_group) {
	case QCOM_CLKS_LPASS:
		return base + LPASS_QDSP6SS;
	case QCOM_CLKS_TURING:
		return base + TURING_QDSP6SS;
	default:
		return 0;
	}
}

TEE_Result q6ss_shutdown(struct qcom_pas_data *data)
{
	TEE_Result res = qcom_clock_pas_reset(data->clk_group);

	if (!res)
		needs_reset[data->clk_group] = false;

	return res;
}

static TEE_Result q6ss_dtb_start(struct qcom_pas_data *data)
{
	vaddr_t q6ss = q6ss_base(data);

	if (!q6ss)
		return TEE_ERROR_GENERIC;

	needs_reset[data->clk_group] = true;

	return pas_q6ss_set_dtb_params(q6ss, data->fw_base, data->fw_size,
				       CHIPINFO_FAMILY_ELIZA);
}

/* The PAS core shuts the image down first (depends_on) */
static TEE_Result q6ss_dtb_shutdown(struct qcom_pas_data *data)
{
	if (!needs_reset[data->clk_group])
		return TEE_SUCCESS;

	return q6ss_shutdown(data);
}

const struct qcom_pas_ops q6ss_dtb_ops = {
	.fw_start = q6ss_dtb_start,
	.fw_shutdown = q6ss_dtb_shutdown,
};

TEE_Result q6ss_boot(vaddr_t q6ss, bool start_core)
{
	/* The EVB and its selection must land before the FSM runs */
	dsb();
	io_write32(q6ss + QDSP6SS_RET_CFG, 0);
	if (start_core)
		qcom_qdsp6ss_core_start(q6ss);

	return qcom_qdsp6ss_boot_fsm(q6ss, QDSP6SS_BOOT_FSM_TIMEOUT_US);
}
