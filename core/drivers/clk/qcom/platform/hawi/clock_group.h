/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef _CLOCK_GROUP_QCOM_H_
#define _CLOCK_GROUP_QCOM_H_

/* GCC, relative to GCC_BASE */
#define GCC_TURING_CFG_AHB_CBCR			0x45010

/* Turing, relative to TURING_BASE */
#define TURING_VAPSS_GDSR			0x2008098
#define TURING_VAPSS_HCP_AHBS_CBCR		0x20080c8
#define TURING_NSPAUX_GDSCR			0x2008204
#define TURING_Q6SS_AHBS_AON_CBCR		0x2008408
#define TURING_ALT_RESET_CTL			0x2018034
#define TURING_IPS_HALTREQ_TO_ACK_FALLBACK_EN	0x2094000
#define TURING_HCP_TBF_CORE_CFG1		0x22c4008
#define TURING_QDSP6SS_RET_CFG			0x230001c
#define TURING_QDSP6SS_PLL			0x2340000
#define TURING_QDSP6SS_CC			0x2344000

/* Turing QDSP6SS core clock controller, relative to TURING_QDSP6SS_CC */
#define TURING_QDSP6SS_CORE_CMD_RCGR		0x20
#define TURING_QDSP6SS_CORE_CFG_RCGR		0x24

#define GDSCR_HW_CONTROL			BIT(1)
#define VAPSS_GDSR_PWR_ON_STATUS		BIT(31)
#define ALT_ARES_BYPASS				BIT(0)
#define TBF_CORE_FORCE_CLK_HALT			BIT(1)
#define NSP_HALTREQ_TO_ACK_FALLBACK_EN		BIT(0)
#define CENG_HALTREQ_TO_ACK_LOOPBACK_EN		BIT(1)
#define NSP_NOC_HALTREQ_TO_ACK_LOOPBACK_EN	BIT(4)
#define QDSP6SS_RET_CFG_RESET			0x3

/* TCSR Turing halt block, relative to TCSR_TURING_BASE */
#define TCSR_TURING_HALTREQ			0x4
#define TCSR_TURING_HALTACK			0x8
#define TCSR_TURING_PWR_ON			0x10
#define TURING2SNOC_HALTREQ			BIT(0)
#define TURING2SNOC_HALTACK			BIT(0)
#define TURING_PWR_ON				BIT(0)

/* RPMH_PDC_COMPUTE_SYNC_RESET, at RPMH_PDC_COMPUTE_BASE */
#define COMPUTE_SYNC_RESET			BIT(0)

/* AOSS_CC_COMPUTESS_RESTART, relative to AOSS_CC_RESTART_BASE */
#define AOSS_CC_COMPUTESS_RESTART		0x14
#define SS_RESTART				BIT(0)

/* SPEL, relative to SPEL_CONFIG_BASE */
#define SPEL_SYS_NSP_PWR_FSM_STATUS		0x448
#define SPEL_NSP_FSM_STATUS_MASK		GENMASK_32(2, 0)
#define SPEL_NSP_FSM_PARKED			0x4

/* Compute PDC sequencer, relative to RPMH_PDC_COMPUTE_SEQ_BASE */
#define PDC_SEQ_PWR_CTRL_OVERRIDE_MASK		0x530
#define PDC_SEQ_PWR_CTRL_OVERRIDE_VAL		0x534
#define PDC_SEQ_PWR_CTRL_SPEL			BIT(10)

/* Q6 core RCG: hardware clock control, source 2 (the Q6 PLL), no divider */
#define Q6RCG_CFG_VALUE				0x100201

/*
 * NSP Q6 Taycan EHA-T PLL at its SVS_L1 rate, 1190.4 MHz. No Turing specific
 * configuration is documented: these are the words the SM8975 camera, GPU
 * and video clock controllers program into their Taycan EHA-T PLLs.
 */
#define TURING_Q6_PLL_L_VAL			0x3e
#define Q6_PLL_CAL_L_VAL			0x48
#define Q6_PLL_CONFIG_CTL			0xa5c400e7
#define Q6_PLL_CONFIG_CTL_U			0x0a8060e0
#define Q6_PLL_CONFIG_CTL_U1			0xf51dea20
#define Q6_PLL_USER_CTL_U			0x00000002

#endif /* _CLOCK_GROUP_QCOM_H_ */
