/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef TARGET_CONFIG_H
#define TARGET_CONFIG_H

/* SM8750 (Pakala): debug UART uart7 (QUPV3_1 SE7), GIC-700 */
#define GENI_UART_REG_BASE		UL(0xa9c000)

#define GICD_BASE			UL(0x16000000)
#define GICR_BASE			UL(0x16080000)
/* Eight redistributors, fewer than the core slots */
#define GICR_SIZE			UL(0x200000)

#define QCOM_RNG_REG_BASE		UL(0x010c1000)

#define DRAM0_BASE			UL(0x80000000)
#define DRAM0_SIZE			UL(0x80000000)
#define DRAM1_BASE			ULL(0x880000000)
#define DRAM1_SIZE			ULL(0x180000000)
#define DRAM2_BASE			ULL(0xa00000000)
#define DRAM2_SIZE			ULL(0x200000000)

#define GCC_BASE			UL(0x00100000)
#define GCC_SIZE			UL(0x001f0000)

/* SMEM, holding the chip info the DSP boot parameters carry */
#define SMEM_BASE			UL(0x81d00000)
#define SMEM_SIZE			UL(0x00200000)

/* TCSR_TURING_HALT* (TCSR_MUTEX 0x01f40000) */
#define TCSR_MUTEX_BASE			UL(0x01f40000)
#define TCSR_MUTEX_SIZE			UL(0x00080000)

/* RPMH_PDC_COMPUTE_SYNC_RESET */
#define RPMH_PDC_COMPUTE_BASE		UL(0x0b5eb000)
#define RPMH_PDC_COMPUTE_SIZE		UL(0x00001000)

/* AOSS_CC_COMPUTESS_RESTART */
#define AOSS_CC_RESTART_BASE		UL(0x0c2f7000)
#define AOSS_CC_RESTART_SIZE		UL(0x00001000)
#define AOSS_CC_COMPUTESS_RESTART	0x20

/* Turing (CDSP) subsystem window */
#define TURING_BASE			UL(0x30000000)
#define TURING_SIZE			UL(0x02400000)

/* QDSP6SS of the CDSP, from TURING_BASE */
#define TURING_QDSP6SS			0x2300000

#endif /* TARGET_CONFIG_H */
