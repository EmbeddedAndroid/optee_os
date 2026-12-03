/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef PAS_CAMERA_H
#define PAS_CAMERA_H

#include <stdint.h>

#include "pas_subsys.h"

/*
 * struct pas_camera_data : subsystem_data of a camera ICP subsystem.
 *
 * @qos: ICP_SYS_ACCESS value (bus QoS of the ICP)
 * @dom_mask_offset: offset from ICP_SYS of the domain ID mask registers the
 *		     ICP firmware checks, or 0 if the ICP has none
 */
struct pas_camera_data {
	uint32_t qos;
	uint32_t dom_mask_offset;
};

extern const struct qcom_pas_ops pas_camera_icp_ops;

#endif /* PAS_CAMERA_H */
