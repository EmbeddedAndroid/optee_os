/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef TARGET_CONFIG_H
#define TARGET_CONFIG_H

#define GENI_UART_REG_BASE		UL(0x894000)

#define QCOM_RNG_REG_BASE		UL(0x010c1000)

/* QMP mailbox to the TME and the APSS doorbell that signals it */
#define TME_QMP_MBOX_BASE		UL(0x22002800)
#define TME_QMP_MBOX_SIZE		UL(0x00001000)
#define TME_QMP_SIGNAL_REG		UL(0x17400014)
#define TME_QMP_SIGNAL_VALUE		0x1

#endif /* TARGET_CONFIG_H */
