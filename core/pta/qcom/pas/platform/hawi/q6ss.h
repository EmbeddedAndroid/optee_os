/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef _Q6SS_H_
#define _Q6SS_H_

#include <types_ext.h>

#include "pas_data.h"

/*
 * Hand the DSP its device tree image (@dtb, @dtb_size) and the chip and
 * platform it runs on through the QDSP6SS boot parameters, in the layout
 * the SM8850 CDSP images use.
 */
TEE_Result q6ss_set_dtb_params(vaddr_t q6ss, paddr_t dtb, size_t dtb_size);

/*
 * Release the core and run the boot FSM with the debug configuration
 * cleared, up to its auto-break: the Q6 clocks are set up there.
 */
TEE_Result q6ss_boot_to_break(vaddr_t q6ss);

/* Resume the boot FSM from its auto-break and wait for it to complete */
TEE_Result q6ss_boot_resume(vaddr_t q6ss);

#endif /* _Q6SS_H_ */
