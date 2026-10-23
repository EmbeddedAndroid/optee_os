/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef TARGET_CONFIG_H
#define TARGET_CONFIG_H

/* Glymur and Mahua: debug UART uart21 (QUPV3_2 SE5), GIC-700 */
#define GENI_UART_REG_BASE		UL(0x894000)

#define GICD_BASE			UL(0x17000000)
#define GICR_BASE			UL(0x17080000)
/* 18 redistributors: fewer than the Glymur slots, more than Mahua's */
#define GICR_SIZE			UL(0x480000)

#define QCOM_RNG_REG_BASE		UL(0x010c1000)

/* The CRD has 32 GB: 2 GB below 4 GB and 30 GB from 0x880000000. */
#define DRAM0_BASE			UL(0x80000000)
#define DRAM0_SIZE			UL(0x80000000)
#define DRAM1_BASE			ULL(0x880000000)
#define DRAM1_SIZE			ULL(0x780000000)

#define GCC_BASE			UL(0x00100000)
#define GCC_SIZE			UL(0x00200000)

/* SMEM, where XBL publishes the chip and platform identity */
#define SMEM_BASE			UL(0xffe00000)
#define SMEM_SIZE			UL(0x00200000)

/* Q6 DSP subsystems: ADSP (LPASS) and CDSP (Turing) */
#define LPASS_BASE			UL(0x06000000)
#define LPASS_SIZE			UL(0x02000000)
#define TURING_BASE			UL(0x30000000)
#define TURING_SIZE			UL(0x03000000)

/* Blocks the clock driver and the PAS subsystems share, from those bases */
#define LPASS_QDSP6SS			0x800000
#define TURING_QDSP6SS			0x2300000
#define LPASS_ALT_RESET_Q6SS		0xeea000

/* GPU registers up to, not including, GPUCC */
#define GPU_BASE			UL(0x03d00000)
#define GPU_SIZE			UL(0x00090000)

/*
 * Turing and LPASS halt, LPI NoC Q-channel, compute and audio PDC reset,
 * LPASS host link and AOSS subsystem restart controls
 */
#define TCSR_LPASS_BASE			UL(0x01fb3000)
#define TCSR_LPASS_SIZE			UL(0x00001000)
#define TCSR_TURING_BASE		UL(0x01fbc000)
#define TCSR_TURING_SIZE		UL(0x00001000)
#define TCSR_SOC_HW_VERSION_BASE	UL(0x01fc8000)
#define TCSR_SOC_HW_VERSION_SIZE	UL(0x00001000)
#define TCSR_LPASS_QCHANNEL_BASE	UL(0x01ff7000)
#define TCSR_LPASS_QCHANNEL_SIZE	UL(0x00001000)
#define RPMH_PDC_AUDIO_RST_BASE		UL(0x0b5e7000)
#define RPMH_PDC_AUDIO_RST_SIZE		UL(0x00001000)
#define RPMH_PDC_COMPUTE_RST_BASE	UL(0x0b5ec000)
#define RPMH_PDC_COMPUTE_RST_SIZE	UL(0x00001000)
#define RPMH_PDC_COMPUTE_SEQ_BASE	UL(0x0b2b4000)
#define RPMH_PDC_COMPUTE_SEQ_SIZE	UL(0x00001000)
#define LPASS_HOST_LINK_BASE		UL(0x0ef01000)
#define LPASS_HOST_LINK_SIZE		UL(0x00001000)
#define SPEL_SYS_BASE			UL(0x0ef3b000)
#define SPEL_SYS_SIZE			UL(0x00001000)
#define AOSS_CC_RST_BASE		UL(0x0c2f7000)
#define AOSS_CC_RST_SIZE		UL(0x00001000)

#endif /* TARGET_CONFIG_H */
