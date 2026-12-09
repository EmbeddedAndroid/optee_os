/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef _Q6SS_H_
#define _Q6SS_H_

#include <tee_api_types.h>
#include <types_ext.h>

/* Program the boot address of the QDSP6SS block @q6ss */
void q6ss_set_boot_addr(vaddr_t q6ss, paddr_t addr);

/* Run the boot FSM with the debug configuration cleared */
TEE_Result q6ss_boot(vaddr_t q6ss);

/* Release the core of the QDSP6SS block @q6ss */
void q6ss_start_core(vaddr_t q6ss);

/* Return the retention configuration to its reset value before a reset */
void q6ss_reset_retention(vaddr_t q6ss);

#endif /* _Q6SS_H_ */
