/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef TARGET_CONFIG_H
#define TARGET_CONFIG_H

/* uart7 (QUPV3_1 SE7), the HDK console */
#define GENI_UART_REG_BASE		UL(0xa9c000)

#define GICD_BASE			UL(0x17100000)
#define GICR_BASE			UL(0x17180000)

#define QCOM_RNG_REG_BASE		UL(0x010c1000)

/* 12 GB on the HDK */
#define DRAM0_BASE			UL(0x80000000)
#define DRAM0_SIZE			UL(0x80000000)
#define DRAM1_BASE			ULL(0x880000000)
#define DRAM1_SIZE			ULL(0x280000000)

#define GCC_BASE			UL(0x00100000)
#define GCC_SIZE			UL(0x001f0000)

/* Chip family the DSP device tree images select on */
#define QCOM_CHIP_FAMILY		CHIPINFO_FAMILY_KAILUA

/* SMEM, holding the chip info the DSP boot parameters carry */
#define SMEM_BASE			UL(0x81d00000)
#define SMEM_SIZE			UL(0x00200000)

/* TCSR halt blocks */
#define TCSR_MUTEX_BASE			UL(0x01f40000)
#define TCSR_MUTEX_SIZE			UL(0x00040000)

/* RPMH_PDC_SYNC_RESET: one bit per subsystem */
#define RPMH_PDC_SYNC_RESET_BASE	UL(0x0b5e1000)
#define RPMH_PDC_SYNC_RESET_SIZE	UL(0x00001000)

/* AOSS_CC_LPASS_RESTART, AOSS_CC_COMPUTESS_RESTART */
#define AOSS_CC_RESTART_BASE		UL(0x0c2f7000)
#define AOSS_CC_RESTART_SIZE		UL(0x00001000)
#define AOSS_CC_LPASS_RESTART		0x14
#define AOSS_CC_COMPUTESS_RESTART	0x20

/* LPASS_SYNC_RESET_CTRL (LPASS host link) */
#define LPASS_HOST_LINK_BASE		UL(0x0ef01000)
#define LPASS_HOST_LINK_SIZE		UL(0x00001000)

/* LPASS (ADSP) and Turing (CDSP) subsystem windows */
#define LPASS_BASE			UL(0x06000000)
#define LPASS_SIZE			UL(0x02000000)
#define TURING_BASE			UL(0x30000000)
#define TURING_SIZE			UL(0x02400000)

/* Blocks the clock driver and the PAS subsystems share, from those bases */
#define LPASS_QDSP6SS			0x800000
#define TURING_QDSP6SS			0x2300000

/* IRIS video codec registers, up to the video clock controller */
#define IRIS_BASE			UL(0x0aa00000)
#define IRIS_SIZE			UL(0x000f0000)

/* Adreno GPU, up to the GMU CX broadcast registers */
#define GPU_BASE			UL(0x03d00000)
#define GPU_SIZE			UL(0x00082000)
/* GMU CX BCL broadcast ID, which the zap shader start sets */
#define GPU_GMU_CX_CBCAST_BCL_ID	0x81010
#define GPU_BCL_ID			0x400

#endif /* TARGET_CONFIG_H */
