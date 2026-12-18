// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <io.h>
#include <stdint.h>
#include <trace.h>
#include <util.h>

#include "iris.h"

/* Registers, as offsets from the Iris TZ wrapper */
#define WRAPPER_TZ_XTSS_SW_RESET	0x1000
#define WRAPPER_XTSS_SW_RESET_BIT	BIT(0)

#define WRAPPER_TZ_SEC_0_START_ADDR	0x1038
#define WRAPPER_TZ_SEC_0_END_ADDR	0x103c
#define WRAPPER_TZ_SEC_1_START_ADDR	0x1040
#define WRAPPER_TZ_SEC_1_END_ADDR	0x1044
#define WRAPPER_TZ_SEC_5_START_ADDR	0x1060
#define WRAPPER_TZ_SEC_5_END_ADDR	0x1064

/* Linux tz_cp_config for Hawi: secure and non-secure non-pixel windows */
#define SECURE_NP_START		U(0x0d000000)
#define SECURE_NP_SIZE		U(0x25000000)
#define NONSECURE_NP_START	U(0x32000000)
#define NONSECURE_NP_SIZE	U(0xcdc00000)

struct iris_reg {
	uint32_t offset;
	uint32_t value;
};

/*
 * Per-port stream ID index tables of the two cores, as the stock Hawi
 * video bring-up programs them. Without them every port emits the
 * non-pixel SID and pixel buffers fault.
 */
static const struct iris_reg port_sid_tables[] = {
	{ 0x2280, 0x00040404 },
	{ 0x2284, 0x04020202 },
	{ 0x2288, 0x02000200 },
	{ 0x228c, 0x00000000 },
	{ 0x2290, 0x02020200 },
	{ 0x2294, 0x01060606 },
	{ 0x2298, 0x06020202 },
	{ 0x229c, 0x02010202 },
	{ 0x22a0, 0x01010101 },
	{ 0x22a4, 0x02020201 },
	{ 0x22a8, 0x010a0a0a },
	{ 0x22ac, 0x0a020202 },
	{ 0x22b0, 0x02010202 },
	{ 0x22b4, 0x01010101 },
	{ 0x22b8, 0x02020201 },
	{ 0x22bc, 0x09070707 },
	{ 0x22c0, 0x07020202 },
	{ 0x22c4, 0x02090202 },
	{ 0x22c8, 0x09090909 },
	{ 0x22cc, 0x02020202 },
	{ 0x2100, 0x04040404 },
	{ 0x2104, 0x00000000 },
	{ 0x2108, 0x02020000 },
	{ 0x210c, 0x06060606 },
	{ 0x2110, 0x01010101 },
	{ 0x2114, 0x02020101 },
	{ 0x2118, 0x0a0a0a0a },
	{ 0x211c, 0x01010101 },
	{ 0x2120, 0x02020101 },
	{ 0x2124, 0x07070707 },
	{ 0x2128, 0x09090909 },
	{ 0x212c, 0x02020909 },
	{ 0x2500, 0x04000404 },
	{ 0x2504, 0x00000000 },
	{ 0x2508, 0x00030303 },
	{ 0x250c, 0x00000002 },
	{ 0x2510, 0x02020202 },
	{ 0x2514, 0x06010606 },
	{ 0x2518, 0x01010101 },
	{ 0x251c, 0x01050505 },
	{ 0x2520, 0x01010102 },
	{ 0x2524, 0x02020202 },
	{ 0x2528, 0x0a010a0a },
	{ 0x252c, 0x01010101 },
	{ 0x2530, 0x01050505 },
	{ 0x2534, 0x01010102 },
	{ 0x2538, 0x02020202 },
	{ 0x253c, 0x07090707 },
	{ 0x2540, 0x09090909 },
	{ 0x2544, 0x09080808 },
	{ 0x2548, 0x09090902 },
	{ 0x254c, 0x02020202 },
	{ 0x30e4, 0x00040404 },
	{ 0x30e8, 0x04020202 },
	{ 0x30ec, 0x02020202 },
	{ 0x30f0, 0x02020000 },
	{ 0x30f4, 0x02020202 },
	{ 0x30f8, 0x02020202 },
	{ 0x30fc, 0x02020202 },
	{ 0x3100, 0x02020202 },
	{ 0x32e4, 0x00000404 },
	{ 0x32e8, 0x00030202 },
	{ 0x32ec, 0x02020003 },
	{ 0x32f0, 0x02020202 },
	{ 0x32f4, 0x02020202 },
	{ 0x32f8, 0x02020202 },
};

/*
 * The same tables as the stock Maili (SM8950) hypervisor programs them
 * at video start: other registers and values than on Hawi.
 */
static const struct iris_reg maili_port_sid_tables[] = {
	{ 0x2140, 0x42220444 },
	{ 0x2144, 0x00002020 },
	{ 0x2148, 0x62221666 },
	{ 0x214c, 0x11112122 },
	{ 0x20e0, 0x00004444 },
	{ 0x20e4, 0x00000000 },
	{ 0x20e8, 0x11116666 },
	{ 0x20ec, 0x00000011 },
	{ 0x2180, 0x00004044 },
	{ 0x2184, 0x00000333 },
	{ 0x2188, 0x11116166 },
	{ 0x218c, 0x11101555 },
};

static vaddr_t iris_tz_base(struct qcom_pas_data *data)
{
	vaddr_t base = io_pa_or_va(&data->base, data->size);

	return base ? base + IRIS_WRAPPER_TZ_REG_BASE : 0;
}

static TEE_Result iris_start(struct qcom_pas_data *data,
			      const struct iris_reg *tbl, size_t n)
{
	vaddr_t tz = 0;
	size_t i = 0;

	if (!data->fw_base) {
		EMSG("iris: FW not loaded");
		return TEE_ERROR_NO_DATA;
	}

	if (!data->fw_size || data->fw_size > SECURE_NP_START) {
		EMSG("iris: firmware size %#zx outside the CP layout",
		     data->fw_size);
		return TEE_ERROR_BAD_PARAMETERS;
	}

	tz = iris_tz_base(data);
	if (!tz)
		return TEE_ERROR_GENERIC;

	if (!(io_read32(tz + WRAPPER_TZ_XTSS_SW_RESET) &
	      WRAPPER_XTSS_SW_RESET_BIT)) {
		DMSG("iris: subsystem already running, skipping bring-up");
		return TEE_SUCCESS;
	}

	io_write32(tz + WRAPPER_TZ_SEC_0_START_ADDR, 0);
	io_write32(tz + WRAPPER_TZ_SEC_0_END_ADDR, data->fw_size);
	io_write32(tz + WRAPPER_TZ_SEC_1_START_ADDR, SECURE_NP_START);
	io_write32(tz + WRAPPER_TZ_SEC_1_END_ADDR,
		   SECURE_NP_START + SECURE_NP_SIZE);
	io_write32(tz + WRAPPER_TZ_SEC_5_START_ADDR, NONSECURE_NP_START);
	io_write32(tz + WRAPPER_TZ_SEC_5_END_ADDR,
		   NONSECURE_NP_START + NONSECURE_NP_SIZE);

	for (i = 0; i < n; i++)
		io_write32(tz + tbl[i].offset, tbl[i].value);

	io_write32(tz + WRAPPER_TZ_XTSS_SW_RESET, 0);

	return TEE_SUCCESS;
}

static TEE_Result iris_fw_start(struct qcom_pas_data *data)
{
	return iris_start(data, port_sid_tables, ARRAY_SIZE(port_sid_tables));
}

static TEE_Result maili_iris_fw_start(struct qcom_pas_data *data)
{
	return iris_start(data, maili_port_sid_tables,
			  ARRAY_SIZE(maili_port_sid_tables));
}

static TEE_Result iris_fw_shutdown(struct qcom_pas_data *data)
{
	vaddr_t tz = iris_tz_base(data);

	if (!tz)
		return TEE_ERROR_GENERIC;

	io_setbits32(tz + WRAPPER_TZ_XTSS_SW_RESET, WRAPPER_XTSS_SW_RESET_BIT);

	return TEE_SUCCESS;
}

static TEE_Result iris_fw_set_state(struct qcom_pas_data *data, bool power_on)
{
	if (power_on)
		return iris_fw_start(data);

	return iris_fw_shutdown(data);
}

static TEE_Result maili_iris_fw_set_state(struct qcom_pas_data *data,
					   bool power_on)
{
	if (power_on)
		return maili_iris_fw_start(data);

	return iris_fw_shutdown(data);
}

const struct qcom_pas_ops maili_iris_ops = {
	.fw_start = maili_iris_fw_start,
	.fw_shutdown = iris_fw_shutdown,
	.fw_set_state = maili_iris_fw_set_state,
};

const struct qcom_pas_ops iris_ops = {
	.fw_start = iris_fw_start,
	.fw_shutdown = iris_fw_shutdown,
	.fw_set_state = iris_fw_set_state,
};
