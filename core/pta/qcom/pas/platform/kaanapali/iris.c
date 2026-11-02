// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/qcom/chipinfo/chipinfo.h>
#include <io.h>
#include <mm/core_mmu.h>
#include <stdbool.h>
#include <stdint.h>
#include <trace.h>
#include <util.h>

#include "iris.h"
#include "pas_iris.h"

/* Registers, as offsets from IRIS_BASE */
#define WRAPPER_TSW_SEC_START_ADDR(n)		(0x000c1038 + (n) * 8)
#define WRAPPER_TSW_SEC_END_ADDR(n)		(0x000c103c + (n) * 8)
#define WRAPPER_TSW_SEC_0_SID			0x000c10b8

#define SS_TSW_SEC_THRESHOLD_AV1_OVERWRITE_0	0x000c2044
#define SS_TSW_SEC_THRESHOLD_AV1_OVERWRITE_1	0x000c2048
#define SS_TSW_SEC_THRESHOLD_AV1_METADATA	0x000c204c
#define SS_TSW_SEC_THRESHOLD_AV1_METADATA_RSVD	0x000c2050
#define SS_TSW_SEC_DS_THRESHOLD			0x000c2054
#define SS_TSW_SEC_THRESHOLD_AV1		0x000c2058
#define SS_TSW_CP_VP8_SECURE_OVERRIDE_DEC	0x000c20a4
#define SS_TSW_CP_VP9_SECURE_OVERRIDE_DEC	0x000c20a8

/*
 * Memory regions of the core's own accesses, end exclusive: the firmware
 * (region 0) from 0, the secure non-pixel (region 1) and non-secure
 * non-pixel (region 5) windows Linux passes for Kaanapali, with the codes
 * of their streams in SEC_0_SID.
 */
#define IRIS_REGION_FW			0
#define IRIS_REGION_SECURE_NP		1
#define IRIS_REGION_NONSECURE_NP	5
#define IRIS_SECURE_NP_START		0x01000000
#define IRIS_SECURE_NP_END		0x25800000
#define IRIS_NONSECURE_NP_START		0x25800000
#define IRIS_NONSECURE_NP_END		0xffc00000

struct iris_reg {
	uint32_t offset;
	uint32_t value;
};

/* Codec and APV buffer-to-stream tables of chip version 2.0 */
static const struct iris_reg iris_sid_tables_r2[] = {
	{ 0x000c2140, 0x42220444 },	/* codec CCE partition 0 */
	{ 0x000c2144, 0x00002020 },
	{ 0x000c2148, 0x62221666 },	/* codec CCE partition 1 */
	{ 0x000c214c, 0x11112122 },
	{ 0x000c20e0, 0x00004444 },	/* codec BSE partition 0 */
	{ 0x000c20e4, 0x00000000 },
	{ 0x000c20e8, 0x11116666 },	/* codec BSE partition 1 */
	{ 0x000c20ec, 0x00000011 },
	{ 0x000c2180, 0x00004044 },	/* codec VPP partition 0 */
	{ 0x000c2184, 0x00000333 },
	{ 0x000c2188, 0x11116166 },	/* codec VPP partition 1 */
	{ 0x000c218c, 0x11101555 },
	{ 0x000c30e4, 0x42220444 },	/* APV CCE partition 0 */
	{ 0x000c30e8, 0x00002222 },
	{ 0x000c30f0, 0x22222222 },	/* APV CCE partition 1 */
	{ 0x000c30f4, 0x22222222 },
	{ 0x000c3144, 0x03220044 },	/* APV VPP partition 0 */
	{ 0x000c3148, 0x00000003 },
	{ 0x000c3150, 0x22222222 },	/* APV VPP partition 1 */
	{ 0x000c3154, 0x22222222 },
};

/* Region stream codes: firmware 2 and secure non-pixel 1 from 2.0 on */
#define IRIS_SEC_0_SID_R1		0x00000002
#define IRIS_SEC_0_SID_R2		0x00000012

static void iris_program_thresholds(vaddr_t base)
{
	io_write32(base + SS_TSW_SEC_DS_THRESHOLD, IRIS_SEC_DS_THRESHOLD);
	io_write32(base + SS_TZ_SEC_THRESHOLD_HEVC, IRIS_SEC_HEVC_THRESHOLD);
	io_write32(base + SS_TZ_SEC_THRESHOLD_H264, IRIS_SEC_H264_THRESHOLD);
	io_write32(base + SS_TZ_SEC_THRESHOLD_MP2, IRIS_SEC_MP2_THRESHOLD);
	io_write32(base + SS_TSW_SEC_THRESHOLD_AV1, 0xc00);
	io_write32(base + SS_TSW_SEC_THRESHOLD_AV1_OVERWRITE_0, 0x86ffffff);
	io_write32(base + SS_TSW_SEC_THRESHOLD_AV1_OVERWRITE_1, 0x84ffffff);
	io_write32(base + SS_TSW_SEC_THRESHOLD_AV1_METADATA, 0x500);
	io_write32(base + SS_TSW_SEC_THRESHOLD_AV1_METADATA_RSVD, 0x500);
	io_write32(base + SS_TZ_SEC_THRESHOLD_NON_VCL_HEVC, 335872);
	io_write32(base + SS_TZ_SEC_THRESHOLD_NON_VCL_H264, 335872);
	io_write32(base + SS_TZ_SEC_THRESHOLD_NON_VCL_MP2,
		   IRIS_SEC_MP2_NON_VCL_THRESHOLD);
	io_write32(base + SS_TSW_CP_VP8_SECURE_OVERRIDE_DEC, 0);
	io_write32(base + SS_TSW_CP_VP9_SECURE_OVERRIDE_DEC, 0);
}

/* Chips before version 2.0 leave the tables empty */
static TEE_Result iris_program_sids(vaddr_t base)
{
	uint32_t ver = chipinfo_get_chip_version();
	bool r2 = ver >= CHIPINFO_VERSION(2, 0);
	size_t n = 0;

	if (ver == CHIPINFO_VERSION_UNKNOWN) {
		EMSG("Iris: chip version unknown");
		return TEE_ERROR_BAD_STATE;
	}

	for (n = 0; n < ARRAY_SIZE(iris_sid_tables_r2); n++)
		io_write32(base + iris_sid_tables_r2[n].offset,
			   r2 ? iris_sid_tables_r2[n].value : 0);

	/* A secure-only write that is dropped reads back as 0 */
	return pas_iris_write_check(base, WRAPPER_TSW_SEC_0_SID,
				    r2 ? IRIS_SEC_0_SID_R2 : IRIS_SEC_0_SID_R1);
}

static void iris_set_region(vaddr_t base, unsigned int n, uint32_t start,
			    uint32_t end)
{
	io_write32(base + WRAPPER_TSW_SEC_START_ADDR(n), start);
	io_write32(base + WRAPPER_TSW_SEC_END_ADDR(n), end);
}

/*
 * The regions and their stream codes are lost when the core powers down.
 * The firmware region ends on a page.
 */
static TEE_Result iris_release(vaddr_t base, size_t fw_size)
{
	TEE_Result res = TEE_ERROR_GENERIC;

	iris_set_region(base, IRIS_REGION_FW, 0,
			ROUNDUP(fw_size, SMALL_PAGE_SIZE));
	iris_set_region(base, IRIS_REGION_SECURE_NP, IRIS_SECURE_NP_START,
			IRIS_SECURE_NP_END);
	iris_set_region(base, IRIS_REGION_NONSECURE_NP,
			IRIS_NONSECURE_NP_START, IRIS_NONSECURE_NP_END);

	iris_program_thresholds(base);
	res = iris_program_sids(base);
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
