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

/* Release the core and run the boot FSM with the debug configuration cleared */
TEE_Result q6ss_boot(vaddr_t q6ss);

/*
 * As q6ss_boot(), up to the FSM's auto-break: the Q6 clocks are set up
 * there, and qcom_qdsp6ss_boot_fsm_resume() completes it.
 */
TEE_Result q6ss_boot_to_break(vaddr_t q6ss);

/* Return the retention configuration to its reset value before a reset */
void q6ss_reset_retention(vaddr_t q6ss);

#endif /* _Q6SS_H_ */
