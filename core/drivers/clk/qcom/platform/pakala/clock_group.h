/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef _CLOCK_GROUP_QCOM_H_
#define _CLOCK_GROUP_QCOM_H_

/* GCC, relative to GCC_BASE */
#define GCC_TURING_CFG_AHB_CBCR			0x45008

/* Turing, relative to TURING_BASE */
#define TURING_NSPAUX_GDSCR			0x2008304
#define TURING_NSPNOC_CBCR			0x2008348
#define TURING_Q6SS_Q6_AXIM_CBCR		0x2008404
#define TURING_Q6SS_AHBS_AON_CBCR		0x2008410
#define TURING_Q6_AXIM_QACTIVE_OVERRIDE		0x2082008
#define TURING_CENG_CTRL			0x2260010
#define TURING_QDSP6SS_PLL			0x2340000
#define TURING_QDSP6SS_CC			0x2348000

/* Turing QDSP6SS core clock controller, relative to TURING_QDSP6SS_CC */
#define TURING_QDSP6SS_CORE_CMD_RCGR		0x20
#define TURING_QDSP6SS_CORE_CFG_RCGR		0x24
#define TURING_QDSP6SS_CORE_CBCR		0x40

#define GDSCR_HW_CONTROL			BIT(1)
#define CENG_QACTIVE_EN				BIT(4)
#define CENG_CORE_CGC_DIS			BIT(30)

/* Q6 core RCG: source 2 (the Q6 PLL), no divider */
#define Q6RCG_CFG_VALUE				0x201

#define TURING_Q6_PLL_L_VAL			0x33
#define TURING_Q6_PLL_CAL_L_VAL			0x48
#define TURING_Q6_PLL_CONFIG_CTL		0x19660387
#define TURING_Q6_PLL_CONFIG_CTL_U		0x098060a0
#define TURING_Q6_PLL_CONFIG_CTL_U1		0xb416cb20
#define TURING_Q6_PLL_USER_CTL			0x00000000
#define TURING_Q6_PLL_USER_CTL_U		0x00000002

#endif /* _CLOCK_GROUP_QCOM_H_ */
