/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef TARGET_CONFIG_H
#define TARGET_CONFIG_H

/* X1E80100 (Hamoa): debug UART uart21 (QUPV3_2 SE5), GIC-700 */
#define GENI_UART_REG_BASE		UL(0x894000)

#define GICD_BASE			UL(0x17000000)
#define GICR_BASE			UL(0x17080000)

#define QCOM_RNG_REG_BASE		UL(0x010c1000)

#define DRAM0_BASE			UL(0x80000000)
#define DRAM0_SIZE			UL(0x80000000)
#define DRAM1_BASE			ULL(0x880000000)
#define DRAM1_SIZE			ULL(0x780000000)
#define DRAM2_BASE			ULL(0x8800000000)
#define DRAM2_SIZE			ULL(0x800000000)

#define GCC_BASE			UL(0x00100000)
#define GCC_SIZE			UL(0x00200000)

/* SMEM, holding the chip info the DSP boot parameters carry */
#define SMEM_BASE			UL(0xffe00000)
#define SMEM_SIZE			UL(0x00200000)

/* LPASS (ADSP) and Turing (CDSP) subsystem windows */
#define LPASS_BASE			UL(0x06000000)
#define LPASS_SIZE			UL(0x01e0c000)
#define TURING_BASE			UL(0x30000000)
#define TURING_SIZE			UL(0x02400000)

/* Blocks the clock driver and the PAS subsystems share, from those bases */
#define LPASS_QDSP6SS			0x800000
#define TURING_QDSP6SS			0x2300000

/* QFPROM corrected fuses, holding the CDSP ACD calibration */
#define QFPROM_CORR_BASE		UL(0x221c2000)
#define QFPROM_CORR_SIZE		UL(0x00002000)

#endif /* TARGET_CONFIG_H */
