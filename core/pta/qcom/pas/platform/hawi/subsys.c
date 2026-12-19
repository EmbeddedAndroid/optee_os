// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/qcom/chipinfo.h>
#include <platform_config.h>
#include <pta_qcom_pas.h>
#include <stddef.h>
#include <util.h>

#include "cdsp.h"
#include "eva.h"
#include "iris.h"
#include "lpass.h"
#include "pas_subsys.h"

/* Each DSP start hands the DSP its device tree image, loaded before it */
static const uint32_t adsp_deps[] = { DTB_ID_QDSP6, 0 };
static const uint32_t cdsp_deps[] = { DTB_ID_TURING, 0 };

static struct qcom_pas_subsys subsystems[] = {
	{
		.data = {
			.pas_id = DTB_ID_QDSP6,
		},
		.ops = &adsp_dtb_ops,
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
		.ops = &adsp_ops,
		.reset_seq = QCOM_PAS_RESET_CLK_ENABLE,
	},
	{
		.data = {
			.pas_id = DTB_ID_TURING,
		},
		.ops = &cdsp_dtb_ops,
		.reset_seq = QCOM_PAS_RESET_NONE,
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
		.reset_seq = QCOM_PAS_RESET_CLK_ENABLE,
	},
};

/* The SM8950 runs the same subsystems with its own resource tables */
static struct qcom_pas_subsys maili_subsystems[] = {
	{
		.data = {
			.pas_id = DTB_ID_QDSP6,
		},
		.ops = &adsp_dtb_ops,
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
		.ops = &maili_adsp_ops,
		.reset_seq = QCOM_PAS_RESET_CLK_ENABLE,
	},
	{
		.data = {
			.pas_id = DTB_ID_TURING,
		},
		.ops = &cdsp_dtb_ops,
		.reset_seq = QCOM_PAS_RESET_NONE,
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
		.ops = &maili_cdsp_ops,
		.reset_seq = QCOM_PAS_RESET_CLK_ENABLE,
	},
	{
		.data = {
			.pas_id = PAS_ID_IRIS,
			.base.pa = IRIS_BASE,
			.size = IRIS_SIZE,
			.map_type = MEM_AREA_IO_NSEC,
		},
		.ops = &maili_iris_ops,
		.reset_seq = QCOM_PAS_RESET_NONE,
	},
	{
		.data = {
			.pas_id = PAS_ID_EVA,
			.base.pa = EVA_BASE,
			.size = EVA_SIZE,
			.map_type = MEM_AREA_IO_NSEC,
		},
		.ops = &maili_eva_ops,
		.reset_seq = QCOM_PAS_RESET_NONE,
	},
};

struct qcom_pas_subsys *qcom_pas_platform_subsys(size_t *count)
{
	switch (chipinfo_get_chip_family()) {
	case CHIPINFO_FAMILY_HAWI:
		*count = ARRAY_SIZE(subsystems);
		return subsystems;
	case CHIPINFO_FAMILY_MAILI:
		*count = ARRAY_SIZE(maili_subsystems);
		return maili_subsystems;
	default:
		*count = 0;
		return NULL;
	}
}
