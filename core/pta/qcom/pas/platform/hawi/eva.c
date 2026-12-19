// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <io.h>
#include <stdint.h>
#include <trace.h>
#include <util.h>

#include "eva.h"

/* Registers, as offsets from the EVA TZ wrapper */
#define WRAPPER_TZ_XTSS_SW_RESET	0x1000
#define WRAPPER_XTSS_SW_RESET_BIT	BIT(0)

/* Firmware window of the core, as the stock SM8950 hypervisor sets it */
#define EVA_FW_WINDOW_END		U(0x01000000)

struct eva_reg {
	uint32_t offset;
	uint32_t value;
};

/*
 * Region windows (CPA 0x1020, FW 0x1028, non-pixel 0x1030, 0x1038) and
 * stream ID tables (0x23xx), in the order and with the values the stock
 * SM8950 hypervisor writes them before it releases the core.
 */
static const struct eva_reg maili_eva_regs[] = {
	{ 0x1028, 0x00000000 },
	{ 0x102c, 0x00ffffff },
	{ 0x1020, 0x00000000 },
	{ 0x1024, 0x4b000000 },
	{ 0x1030, 0x01000000 },
	{ 0x1034, 0x26800000 },
	{ 0x1038, 0xffe00000 },
	{ 0x103c, 0xffe00000 },
	{ 0x2340, 0x00000000 },
	{ 0x2348, 0x00044330 },
	{ 0x2350, 0x00044370 },
	{ 0x2358, 0x00000070 },
	{ 0x2300, 0x00000000 },
	{ 0x2308, 0x00044430 },
	{ 0x2310, 0x00044430 },
	{ 0x2380, 0x00000000 },
	{ 0x2388, 0x00444330 },
	{ 0x2390, 0x00444370 },
};

static vaddr_t eva_tz_base(struct qcom_pas_data *data)
{
	vaddr_t base = io_pa_or_va(&data->base, data->size);

	return base ? base + EVA_WRAPPER_TZ_REG_BASE : 0;
}

static TEE_Result maili_eva_fw_start(struct qcom_pas_data *data)
{
	vaddr_t tz = 0;
	size_t i = 0;

	if (!data->fw_base) {
		EMSG("eva: FW not loaded");
		return TEE_ERROR_NO_DATA;
	}

	if (!data->fw_size || data->fw_size > EVA_FW_WINDOW_END) {
		EMSG("eva: firmware size %#zx outside the FW window",
		     data->fw_size);
		return TEE_ERROR_BAD_PARAMETERS;
	}

	tz = eva_tz_base(data);
	if (!tz)
		return TEE_ERROR_GENERIC;

	if (!(io_read32(tz + WRAPPER_TZ_XTSS_SW_RESET) &
	      WRAPPER_XTSS_SW_RESET_BIT)) {
		DMSG("eva: core already running, skipping bring-up");
		return TEE_SUCCESS;
	}

	for (i = 0; i < ARRAY_SIZE(maili_eva_regs); i++)
		io_write32(tz + maili_eva_regs[i].offset,
			   maili_eva_regs[i].value);

	io_clrbits32(tz + WRAPPER_TZ_XTSS_SW_RESET, WRAPPER_XTSS_SW_RESET_BIT);

	return TEE_SUCCESS;
}

static TEE_Result eva_fw_shutdown(struct qcom_pas_data *data)
{
	vaddr_t tz = eva_tz_base(data);

	if (!tz)
		return TEE_ERROR_GENERIC;

	io_setbits32(tz + WRAPPER_TZ_XTSS_SW_RESET, WRAPPER_XTSS_SW_RESET_BIT);

	return TEE_SUCCESS;
}

static TEE_Result maili_eva_fw_set_state(struct qcom_pas_data *data,
					 bool power_on)
{
	if (power_on)
		return maili_eva_fw_start(data);

	return eva_fw_shutdown(data);
}

const struct qcom_pas_ops maili_eva_ops = {
	.fw_start = maili_eva_fw_start,
	.fw_shutdown = eva_fw_shutdown,
	.fw_set_state = maili_eva_fw_set_state,
};
