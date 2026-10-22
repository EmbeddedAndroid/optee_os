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

#endif /* TARGET_CONFIG_H */
