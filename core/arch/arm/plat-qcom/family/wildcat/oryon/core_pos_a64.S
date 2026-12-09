/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <asm.S>
#include <arm.h>

#if defined(CFG_CORE_SEL2_SPMC) || defined(CFG_DYN_CLUSTER_SHIFT) || \
	CFG_CORE_THREAD_SHIFT != 0
#error "Oryon get_core_pos_mpidr() supports none of these configurations"
#endif

/*
 * Oryon cores have Aff0 = 0, Aff1 = core and Aff2 = cluster in MPIDR_EL1.
 * The generic get_core_pos_mpidr() reads that layout only with MT set; with
 * MT clear it takes Aff0 as the core and Aff1 as the cluster. Number the
 * cores (cluster << CFG_CORE_CLUSTER_SHIFT) + core whatever MT says.
 */
FUNC get_core_pos_mpidr , :
	ubfx	x1, x0, #MPIDR_AFF1_SHIFT, #MPIDR_AFFINITY_BITS
	ubfx	x0, x0, #MPIDR_AFF2_SHIFT, #MPIDR_AFFINITY_BITS
	add	x0, x1, x0, lsl #(CFG_CORE_CLUSTER_SHIFT)
	ret
END_FUNC get_core_pos_mpidr
