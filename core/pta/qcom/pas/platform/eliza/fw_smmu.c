// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) 2026, Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <pas_fw_smmu.h>
#include <pta_qcom_pas.h>
#include <stdint.h>
#include <util.h>

#define APPS_SMMU_BASE		0x15000000

/*
 * Carveouts as reserved by the SM7750 device tree. Listed from the lowest
 * claimed group up: ADSP SMR 188/189 CB 109, CDSP SMR 190 CB 110, iris
 * SMR 191 CB 111, above the secure device streams.
 */
static const struct pas_fw_smmu_stream apps_streams[] = {
	{
		.pas_id = PAS_ID_QDSP6,
		.smr = { 0x1000, 0x100c },
		.carveouts = {
			{ .pa = 0x99e00000, .size = 0x2a00000 },
			{ .pa = 0x99d80000, .size = 0x80000 },
		},
		.dtb_pas_id = DTB_ID_QDSP6,
		.fw_iova = UINT64_MAX,
		.use_rsc = true,
	},
	{
		.pas_id = PAS_ID_TURING,
		.smr = { 0x0c00 },
		.carveouts = {
			{ .pa = 0x98900000, .size = 0x1400000 },
			{ .pa = 0x99d00000, .size = 0x80000 },
		},
		.dtb_pas_id = DTB_ID_TURING,
		.fw_iova = UINT64_MAX,
		.use_rsc = true,
	},
	/* The iris core runs its firmware from IOVA 0 */
	{
		.pas_id = PAS_ID_IRIS,
		.smr = { 0x1942 },
		.carveouts = {
			{ .pa = 0x95f00000, .size = 0x800000 },
		},
		.fw_iova = 0,
		.keep_after_stop = true,
	},
};

static const struct pas_fw_smmu_instance instances[] = {
	{
		.base = APPS_SMMU_BASE,
		.streams = apps_streams,
		.nr_streams = ARRAY_SIZE(apps_streams),
	},
};

const struct pas_fw_smmu_instance *pas_fw_smmu_platform(size_t *count)
{
	*count = ARRAY_SIZE(instances);
	return instances;
}
