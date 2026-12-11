// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/qcom/smmu.h>
#include <inttypes.h>
#include <io.h>
#include <stdint.h>
#include <trace.h>
#include <util.h>

#include "gpu.h"

/* Relative to GPU_BASE */
#define GPU_CP_SECVID_UCODE_TRUSTED_BASE_LO	0x3c000
#define GPU_CP_SECVID_UCODE_TRUSTED_BASE_HI	0x3c004
#define GPU_CP_SECVID_CP_TRUST_CONFIGURE	0x3c008

/* SECURESQEEN only: bit 1 disables the debug aperture protection */
#define CP_TRUST_CONFIGURE_SECURESQEEN		BIT(0)

#define ADRENO_SMMU_BASE	0x03da0000

#ifdef CFG_QCOM_GPU_SECURE_STREAM
/*
 * The GPU protected stream's bank: claimed at the first start, programmed
 * again at every later one, since Linux resets the GPU SMMU on resume
 */
static TEE_Result gpu_secure_stream(void)
{
	TEE_Result res = qcom_smmu_devperm_late_claim(ADRENO_SMMU_BASE);

	if (res)
		EMSG("GPU protected stream not claimed: %#"PRIx32, res);
	return res;
}
#else
static TEE_Result gpu_secure_stream(void)
{
	return TEE_SUCCESS;
}
#endif

/* The zap shader image the last auth_and_reset started */
static paddr_t started_base;

/*
 * Point the CP at the loaded zap shader as its trusted microcode and let
 * the SQE enter secure mode. The base register takes a GPU virtual
 * address; no GPU page table is known to map the zap carve-out, so this
 * passes its physical address and relies on an identity view.
 * The registers do not survive a GPU power collapse unless the GDSC
 * retains them, so a resume programs them again.
 */
static TEE_Result gpu_arm(struct qcom_pas_data *data, paddr_t fw_base)
{
	vaddr_t base = io_pa_or_va(&data->base, data->size);
	TEE_Result res = gpu_secure_stream();

	if (res)
		return res;

	io_write32(base + GPU_CP_SECVID_UCODE_TRUSTED_BASE_LO,
		   (uint32_t)fw_base);
	io_write32(base + GPU_CP_SECVID_UCODE_TRUSTED_BASE_HI,
		   (uint32_t)(fw_base >> 32));
	io_write32(base + GPU_CP_SECVID_CP_TRUST_CONFIGURE,
		   CP_TRUST_CONFIGURE_SECURESQEEN);

	return TEE_SUCCESS;
}

static TEE_Result gpu_fw_start(struct qcom_pas_data *data)
{
	TEE_Result res = TEE_SUCCESS;

	if (!data->fw_base)
		return TEE_ERROR_NO_DATA;

	started_base = 0;
	res = gpu_arm(data, data->fw_base);
	if (!res)
		started_base = data->fw_base;
	return res;
}

/*
 * fw_base is set before authentication, and a later image load moves it:
 * re-arm only the image auth_and_reset started
 */
static TEE_Result gpu_fw_set_state(struct qcom_pas_data *data,
				   bool on __unused)
{
	if (!data->loaded || !started_base || data->fw_base != started_base)
		return TEE_ERROR_BAD_STATE;

	return gpu_arm(data, started_base);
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
