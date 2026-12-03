/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef PAS_Q6SS_H
#define PAS_Q6SS_H

#include <stddef.h>
#include <stdint.h>
#include <tee_api_types.h>
#include <types_ext.h>

/*
 * Hand a DSP its device tree image (@dtb, @dtb_size) and the chip it runs
 * on (@family, the chipinfo chip ID and version) through the boot parameter
 * registers of its QDSP6SS block @q6ss, for the DTB stage of a DSP start.
 */
TEE_Result pas_q6ss_set_dtb_params(vaddr_t q6ss, paddr_t dtb, size_t dtb_size,
				   uint32_t family);

#endif /* PAS_Q6SS_H */
