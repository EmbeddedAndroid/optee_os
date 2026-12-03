// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <io.h>
#include <mm/core_memprot.h>
#include <mm/core_mmu.h>
#include <platform_config.h>

#include "gpu.h"
#include "pas_gpu.h"

register_phys_mem(MEM_AREA_IO_SEC, GPU_BASE, GPU_SIZE);

/* Relative to GPU_BASE */
#define GPU_GMU_CX_CBCAST_BCL_ID		0x81010

#define CBCAST_BCL_ID_GPU			0x400

/*
 * Start the zap shader, then set the GPU's BCL broadcast ID. The register
 * loses its contents when the GPU powers down, so suspend and resume
 * program it again.
 */
static TEE_Result gpu_fw_start(struct qcom_pas_data *data)
{
	TEE_Result res = TEE_ERROR_GENERIC;

	res = pas_gpu_zap_ops.fw_start(data);
	if (res)
		return res;

	io_write32(io_pa_or_va(&data->base, data->size) +
		   GPU_GMU_CX_CBCAST_BCL_ID, CBCAST_BCL_ID_GPU);

	return TEE_SUCCESS;
}

static TEE_Result gpu_fw_set_state(struct qcom_pas_data *data,
				   bool on __unused)
{
	return gpu_fw_start(data);
}

static TEE_Result gpu_fw_shutdown(struct qcom_pas_data *data __unused)
{
	return TEE_SUCCESS;
}

const struct qcom_pas_ops gpu_ops = {
	.fw_start = gpu_fw_start,
	.fw_shutdown = gpu_fw_shutdown,
	.fw_set_state = gpu_fw_set_state,
};
