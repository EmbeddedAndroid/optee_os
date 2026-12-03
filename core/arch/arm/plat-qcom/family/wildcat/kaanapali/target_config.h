/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef TARGET_CONFIG_H
#define TARGET_CONFIG_H

/* Kaanapali (SM8850): debug UART uart7 (QUPV3_1 SE7), GIC-700 */
#define GENI_UART_REG_BASE		UL(0xa9c000)

#define GICD_BASE			UL(0x17000000)
#define GICR_BASE			UL(0x17080000)
/* Eight redistributors, fewer than the core slots */
#define GICR_SIZE			UL(0x200000)

#define QCOM_RNG_REG_BASE		UL(0x010c1000)

/* The MTP has 12 GB: 2 GB below 4 GB and 10 GB from 0x880000000. */
#define DRAM0_BASE			UL(0x80000000)
#define DRAM0_SIZE			UL(0x80000000)
#define DRAM1_BASE			ULL(0x880000000)
#define DRAM1_SIZE			ULL(0x280000000)

#define GCC_BASE			UL(0x00100000)
#define GCC_SIZE			UL(0x001f0000)

/* SMEM, holding the socinfo item the DSP boot parameters come from */
#define SMEM_BASE			UL(0x81d00000)
#define SMEM_SIZE			UL(0x00200000)

/* TCSR halt blocks and LPICX Q-channel (TCSR 0x01f40000) */
#define TCSR_MUTEX_BASE			UL(0x01f40000)
#define TCSR_MUTEX_SIZE			UL(0x000c0000)

/* RPMH_PDC_COMPUTE_SYNC_RESET */
#define RPMH_PDC_COMPUTE_BASE		UL(0x0b5ec000)
#define RPMH_PDC_COMPUTE_SIZE		UL(0x00001000)

/* RPMH_PDC_AUDIO_SYNC_RESET */
#define RPMH_PDC_AUDIO_BASE		UL(0x0b5e7000)
#define RPMH_PDC_AUDIO_SIZE		UL(0x00001000)

/* AOSS_CC_LPASS_RESTART, AOSS_CC_COMPUTESS_RESTART */
#define AOSS_CC_RESTART_BASE		UL(0x0c2f7000)
#define AOSS_CC_RESTART_SIZE		UL(0x00001000)
#define AOSS_CC_LPASS_RESTART		0x10
#define AOSS_CC_COMPUTESS_RESTART	0x14

/* LPASS_SYNC_RESET_CTRL (LPASS host link) */
#define LPASS_HOST_LINK_BASE		UL(0x0ef01000)
#define LPASS_HOST_LINK_SIZE		UL(0x00001000)

/* LPASS (ADSP) subsystem window */
#define LPASS_BASE			UL(0x06000000)
#define LPASS_SIZE			UL(0x02000000)

/* Turing (CDSP) subsystem window, up to the QDSP6SS clock controller */
#define TURING_BASE			UL(0x24000000)
#define TURING_SIZE			UL(0x02400000)

/* Iris video codec registers, up to the video clock controller */
#define IRIS_BASE			UL(0x02000000)
#define IRIS_SIZE			UL(0x000f0000)

#endif /* TARGET_CONFIG_H */
