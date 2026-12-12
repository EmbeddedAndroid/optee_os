/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef TARGET_CONFIG_H
#define TARGET_CONFIG_H

/* SM8975 (Hawi): debug UART uart7 (QUPV3_1 SE7), GIC-700 */
#define GENI_UART_REG_BASE		UL(0xa9c000)

#define GICD_BASE			UL(0x17000000)
#define GICR_BASE			UL(0x17080000)

#define QCOM_RNG_REG_BASE		UL(0x010c1000)

/* The SoC DDR windows, not one board's population */
#define DRAM0_BASE			UL(0x80000000)
#define DRAM0_SIZE			UL(0x80000000)
#define DRAM1_BASE			ULL(0x880000000)
#define DRAM1_SIZE			ULL(0x780000000)

#define GCC_BASE			UL(0x00100000)
#define GCC_SIZE			UL(0x00200000)

/* TCSR Turing halt block (CORE_TOP_CSR) */
#define TCSR_TURING_BASE		UL(0x03af4000)
#define TCSR_TURING_SIZE		UL(0x00001000)

/* TCSR LPASS halt block (CORE_TOP_CSR) */
#define TCSR_LPASS_BASE			UL(0x03af5000)
#define TCSR_LPASS_SIZE			UL(0x00001000)

/* TCSR LPICX NoC Q-channel (CORE_TOP_CSR) */
#define TCSR_LPICX_BASE			UL(0x03b0a000)
#define TCSR_LPICX_SIZE			UL(0x00001000)

/* LPASS (ADSP) subsystem window, up to the LPICX NoC */
#define LPASS_BASE			UL(0x06000000)
#define LPASS_SIZE			UL(0x02000000)

/* RPMH_PDC_AUDIO_SYNC_RESET */
#define RPMH_PDC_AUDIO_BASE		UL(0x0b5e7000)
#define RPMH_PDC_AUDIO_SIZE		UL(0x00001000)

/* RPMH_PDC_COMPUTE_SYNC_RESET */
#define RPMH_PDC_COMPUTE_BASE		UL(0x0b5ec000)
#define RPMH_PDC_COMPUTE_SIZE		UL(0x00001000)

/* AOSS_CC_LPASS_RESTART, AOSS_CC_COMPUTESS_RESTART */
#define AOSS_CC_RESTART_BASE		UL(0x0c2f7000)
#define AOSS_CC_RESTART_SIZE		UL(0x00001000)

/* Compute PDC sequencer, holding its power control override */
#define RPMH_PDC_COMPUTE_SEQ_BASE	UL(0x0b2c4000)
#define RPMH_PDC_COMPUTE_SEQ_SIZE	UL(0x00001000)

/* SPEL_CONFIG, holding the SPEL NSP power FSM status */
#define SPEL_CONFIG_BASE		UL(0x0ef3b000)
#define SPEL_CONFIG_SIZE		UL(0x00001000)

/* LPASS_SYNC_RESET_CTRL (LPASS host link) */
#define LPASS_HOST_LINK_BASE		UL(0x0ef01000)
#define LPASS_HOST_LINK_SIZE		UL(0x00001000)

/* Turing (CDSP) subsystem window, up to the QDSP6SS clock controller */
#define TURING_BASE			UL(0x24000000)
#define TURING_SIZE			UL(0x02400000)

/* SMEM, holding the socinfo item the DSP boot parameters come from */
#define SMEM_BASE			UL(0x82700000)
#define SMEM_SIZE			UL(0x00400000)

#endif /* TARGET_CONFIG_H */
