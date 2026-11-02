// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <platform_config.h>
#include <pta_qcom_pas.h>
#include <stddef.h>
#include <util.h>

#include "cdsp.h"
#include "gpu.h"
#include "iris.h"
#include "lpass.h"
#include "pas_iris.h"
#include "pas_subsys.h"

static struct pas_iris_data iris_data;

static const uint32_t adsp_deps[] = { DTB_ID_QDSP6, 0 };
static const uint32_t cdsp_deps[] = { DTB_ID_TURING, 0 };

/*
 * Linux authenticates and resets a DSP's device tree image (the DTB PAS ID)
 * before the DSP image itself: the DTB stage sets the clocks up and passes
 * the DTB to the QDSP6SS, the image stage starts the core.
 */
static struct qcom_pas_subsys subsystems[] = {
	{
		.data = {
			.pas_id = DTB_ID_QDSP6,
			.base.pa = LPASS_BASE,
			.size = LPASS_SIZE,
			.clk_group = QCOM_CLKS_LPASS,
			.map_type = MEM_AREA_IO_SEC,
		},
		.ops = &lpass_dtb_ops,
		/* lpass_dtb_start() restarts LPASS before the clock set-up */
		.reset_seq = QCOM_PAS_RESET_NONE,
	},
	{
		.data = {
			.pas_id = PAS_ID_QDSP6,
			.depends_on = adsp_deps,
			.base.pa = LPASS_BASE,
			.size = LPASS_SIZE,
			.clk_group = QCOM_CLKS_LPASS,
			.map_type = MEM_AREA_IO_SEC,
		},
		.ops = &lpass_ops,
		.reset_seq = QCOM_PAS_RESET_CLK_ENABLE,
	},
	{
		.data = {
			.pas_id = DTB_ID_TURING,
			.base.pa = TURING_BASE,
			.size = TURING_SIZE,
			.clk_group = QCOM_CLKS_TURING,
			.map_type = MEM_AREA_IO_SEC,
		},
		.ops = &cdsp_dtb_ops,
		.reset_seq = QCOM_PAS_RESET_CLK_ENABLE,
	},
	{
		.data = {
			.pas_id = PAS_ID_TURING,
			.depends_on = cdsp_deps,
			.base.pa = TURING_BASE,
			.size = TURING_SIZE,
			.clk_group = QCOM_CLKS_TURING,
			.map_type = MEM_AREA_IO_SEC,
		},
		.ops = &cdsp_ops,
		.reset_seq = QCOM_PAS_RESET_CLK_FULL,
	},
	{
		.data = {
			.pas_id = PAS_ID_GPU,
			.base.pa = GPU_BASE,
			.size = GPU_SIZE,
			.map_type = MEM_AREA_IO_SEC,
		},
		.ops = &gpu_ops,
		.reset_seq = QCOM_PAS_RESET_NONE,
	},
	/* Linux owns the video clocks and powers the core before each call */
	{
		.data = {
			.pas_id = PAS_ID_IRIS,
			.base.pa = IRIS_BASE,
			.size = IRIS_SIZE,
			.map_type = MEM_AREA_IO_NSEC,
			.subsystem_data = &iris_data,
		},
		.ops = &iris_ops,
		.reset_seq = QCOM_PAS_RESET_NONE,
	},
};

struct qcom_pas_subsys *qcom_pas_platform_subsys(size_t *count)
{
	*count = ARRAY_SIZE(subsystems);

	return subsystems;
}
