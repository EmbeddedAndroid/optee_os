/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef _SOCINFO_H_
#define _SOCINFO_H_

#include <stdint.h>
#include <tee_api_types.h>

struct qcom_socinfo {
	uint32_t id;
	uint32_t version;
	uint32_t platform;
	uint32_t platform_version;
	uint32_t platform_subtype;
};

#define CHIP_ID_SM8975		707
#define CHIP_ID_SM8975P		708
#define CHIP_ID_SM8950		735
#define CHIP_ID_SM8950P		741
#define CHIP_ID_SM8975L		755
#define CHIP_ID_SM8975H		760
#define CHIP_ID_CQ8928S		793
#define CHIP_ID_CQ8950S		794

/* ChipInfo families, as the DSP device tree images select on them */
#define CHIP_FAMILY_HAWI	170
#define CHIP_FAMILY_MAILI	173

/* The family of chip @id, 0 if unknown */
uint32_t qcom_chip_family(uint32_t id);

/* Read the chip and platform identity XBL publishes in SMEM */
TEE_Result qcom_socinfo_read(struct qcom_socinfo *info);

#endif /* _SOCINFO_H_ */
