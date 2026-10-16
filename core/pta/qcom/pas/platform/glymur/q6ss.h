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

/*
 * Hand the DSP its device tree image (@dtb, @dtb_size) and the chip it runs
 * on through the QDSP6SS boot parameters.
 */
TEE_Result q6ss_set_dtb_params(vaddr_t q6ss, paddr_t dtb, size_t dtb_size);

/* Release the core and run the boot FSM through */
TEE_Result q6ss_boot(vaddr_t q6ss);

/*
 * Release the core and run the boot FSM up to its break point, ahead of the
 * core clock setup; qcom_qdsp6ss_boot_fsm_resume() completes it.
 */
TEE_Result q6ss_boot_break(vaddr_t q6ss);

#endif /* _Q6SS_H_ */
