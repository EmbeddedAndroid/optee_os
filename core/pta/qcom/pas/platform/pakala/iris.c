// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <io.h>
#include <mm/core_mmu.h>
#include <util.h>

#include "iris.h"
#include "pas_iris.h"

/* HEVC and H.264 non-VCL secure thresholds, raised on SM8750 */
#define SM8750_SEC_NON_VCL_THRESHOLD		335872

static TEE_Result iris_program_sec_session(vaddr_t base)
{
	TEE_Result res = TEE_ERROR_GENERIC;

	pas_iris_clear_overrides(base);
	pas_iris_set_thresholds(base);
	io_write32(base + SS_TZ_SEC_THRESHOLD_AV1, IRIS_SEC_AV1_THRESHOLD);
	io_write32(base + SS_TZ_SEC_THRESHOLD_NON_VCL_HEVC,
		   SM8750_SEC_NON_VCL_THRESHOLD);
	io_write32(base + SS_TZ_SEC_THRESHOLD_NON_VCL_H264,
		   SM8750_SEC_NON_VCL_THRESHOLD);
	io_write32(base + SS_TZ_SEC_THRESHOLD_NON_VCL_MP2,
		   IRIS_SEC_MP2_NON_VCL_THRESHOLD);
	io_write32(base + SS_TZ_CP_VP8_SECURE_OVERRIDE_DEC, 0);
	io_write32(base + SS_TZ_CP_VP9_SECURE_OVERRIDE_DEC, 0);
	io_write32(base + SS_TZ_SEC_SID_F_SECURE_OVERRIDE, 1);

	res = pas_iris_write_check(base, SS_TZ_SEC_SID_1_SECURE_OVERRIDE, 1);
	if (res)
		return res;

	res = pas_iris_write_check(base, SS_TZ_SEC_SID_7_SECURE_OVERRIDE, 1);
	if (res)
		return res;

	io_write32(base + SS_TZ_SEC_SID_C_SECURE_OVERRIDE, 1);
	io_write32(base + SS_TZ_SEC_SID_D_SECURE_OVERRIDE, 1);
	io_write32(base + SS_TZ_SEC_SID_E_SECURE_OVERRIDE, 1);

	return TEE_SUCCESS;
}

/* The firmware window ends on a page */
static TEE_Result iris_release(vaddr_t base, size_t fw_size)
{
	TEE_Result res = TEE_ERROR_GENERIC;

	pas_iris_set_cp_layout(base, ROUNDUP(fw_size, SMALL_PAGE_SIZE));

	res = iris_program_sec_session(base);
	if (res)
		return res;

	pas_iris_release_core(base);

	return TEE_SUCCESS;
}

static TEE_Result iris_fw_start(struct qcom_pas_data *data)
{
	return pas_iris_start_from_reset(data, iris_release);
}

static TEE_Result iris_fw_set_state(struct qcom_pas_data *data, bool power_on)
{
	if (power_on)
		return pas_iris_resume_from_reset(data, iris_release);

	return pas_iris_leave_reset_to_linux(data);
}

const struct qcom_pas_ops iris_ops = {
	.fw_init_image = pas_iris_init_image,
	.fw_start = iris_fw_start,
	.fw_shutdown = pas_iris_leave_reset_to_linux,
	.fw_set_state = iris_fw_set_state,
};
