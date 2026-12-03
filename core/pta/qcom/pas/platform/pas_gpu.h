/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef PAS_GPU_H
#define PAS_GPU_H

#include <stdint.h>

#include "pas_subsys.h"

/*
 * struct pas_gpu_data : optional subsystem_data of a GPU zap shader
 * subsystem.
 *
 * @bcl_id_offset: offset from GPU_BASE of the GMU CX BCL broadcast ID
 *		   register the zap shader start sets
 * @bcl_id: value written there
 */
struct pas_gpu_data {
	uint32_t bcl_id_offset;
	uint32_t bcl_id;
};

extern const struct qcom_pas_ops pas_gpu_zap_ops;

#endif /* PAS_GPU_H */
