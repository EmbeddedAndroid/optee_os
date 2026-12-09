// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <io.h>
#include <stdbool.h>
#include <stdint.h>

#include "pas_iris.h"
#include "venus.h"

/*
 * Registers of the venus wrapper, relative to VENUS_BASE, that sit at other
 * offsets than the iris SS_TZ block
 */
#define WRAPPER_SEC_SID_SECURE_0	0xb1000
#define WRAPPER_SEC_SID_SECURE_8	0xb1040
#define WRAPPER_SEC_SID_COUNT		16
#define WRAPPER_TZ_CP_OVERRIDE		0xc1104
#define WRAPPER_TZ_SEC_SID_E_OVERRIDE	0xc1148
#define WRAPPER_TZ_SEC_THRESHOLD_HEVC	0xc1150
#define WRAPPER_TZ_SEC_THRESHOLD_H264	0xc1154
#define WRAPPER_TZ_SEC_THRESHOLD_NON_VCL_HEVC	0xc116c
#define WRAPPER_TZ_SEC_THRESHOLD_NON_VCL_H264	0xc1170
#define WRAPPER_TZ_SEC_DS_THRESHOLD	0xc1184
#define WRAPPER_TZ_CP_VP8_SECURE_OVERRIDE_DEC	0xc1188
#define WRAPPER_TZ_CP_VP9_SECURE_OVERRIDE_DEC	0xc118c

/*
 * The content protection (CP) range Linux passes for QCM2290 ends higher
 * than on iris; the firmware and CP non-pixel windows are the same.
 */
#define VENUS_CP_END			0x70800000

static vaddr_t venus_sec_sid_reg(vaddr_t base, unsigned int n)
{
	if (n < 8)
		return base + WRAPPER_SEC_SID_SECURE_0 + 4 * n;

	return base + WRAPPER_SEC_SID_SECURE_8 + 4 * (n - 8);
}

static void venus_program_sec(vaddr_t base)
{
	unsigned int n = 0;

	io_write32(base + WRAPPER_TZ_CP_OVERRIDE, 0);
	io_write32(base + WRAPPER_TZ_SEC_SID_E_OVERRIDE, 1);
	for (n = 0; n < WRAPPER_SEC_SID_COUNT; n++)
		io_write32(venus_sec_sid_reg(base, n), 0);

	io_write32(base + WRAPPER_TZ_SEC_DS_THRESHOLD, IRIS_SEC_DS_THRESHOLD);
	io_write32(base + WRAPPER_TZ_SEC_THRESHOLD_HEVC,
		   IRIS_SEC_HEVC_THRESHOLD);
	io_write32(base + WRAPPER_TZ_SEC_THRESHOLD_H264,
		   IRIS_SEC_H264_THRESHOLD);
	io_write32(base + WRAPPER_TZ_SEC_THRESHOLD_NON_VCL_HEVC,
		   IRIS_SEC_HEVC_NON_VCL_THRESHOLD);
	io_write32(base + WRAPPER_TZ_SEC_THRESHOLD_NON_VCL_H264,
		   IRIS_SEC_H264_NON_VCL_THRESHOLD);
	io_write32(base + WRAPPER_TZ_CP_VP8_SECURE_OVERRIDE_DEC, 0);
	io_write32(base + WRAPPER_TZ_CP_VP9_SECURE_OVERRIDE_DEC, 0);
}

/*
 * The wrapper loses its settings when the venus power domain collapses, so
 * they are programmed again on every resume. A core already out of reset is
 * left running.
 */
static TEE_Result venus_release(struct qcom_pas_data *data)
{
	vaddr_t base = io_pa_or_va(&data->base, data->size);

	if (!base)
		return TEE_ERROR_GENERIC;

	if (pas_iris_core_in_reset(base)) {
		pas_iris_set_cp_layout_end(base, data->fw_size, VENUS_CP_END);
		venus_program_sec(base);
		pas_iris_release_core(base);
	}

	return TEE_SUCCESS;
}

static TEE_Result venus_fw_start(struct qcom_pas_data *data)
{
	TEE_Result res = TEE_ERROR_GENERIC;

	res = pas_iris_fill_seed(data);
	if (res)
		return res;

	return venus_release(data);
}

static TEE_Result venus_fw_set_state(struct qcom_pas_data *data, bool on)
{
	TEE_Result res = TEE_ERROR_GENERIC;

	/* A resume before a load is harmless */
	if (!data->loaded)
		return TEE_SUCCESS;

	if (!on)
		return pas_iris_fw_shutdown(data);

	res = pas_iris_check_fw_size(data);
	if (res)
		return res;

	return venus_release(data);
}

const struct qcom_pas_ops venus_ops = {
	.fw_init_image = pas_iris_init_image,
	.fw_start = venus_fw_start,
	.fw_shutdown = pas_iris_fw_shutdown,
	.fw_set_state = venus_fw_set_state,
};
