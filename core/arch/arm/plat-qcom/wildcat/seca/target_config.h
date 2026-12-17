/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026, Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef SECA_TARGET_CONFIG_H
#define SECA_TARGET_CONFIG_H

/* Two of the four Nord NSPs and two of the three HPASS DSPs remain. */
#define CDSP_COUNT			2
#define HPASS_Q6_COUNT			2

#define DTB_CHIP_FAMILY_ID		0x00af02e6

/* SecaAU keeps the Nord address map for everything OP-TEE uses. */
#include "../nord/target_config.h"

/*
 * The GIC keeps all 18 Nord redistributor frames; the probe walks past
 * the frames of the 12 CPUs up to GICR_TYPER.Last, so map them all.
 */
#define GICR_COUNT			18

/* LUT keys of the ICE in the UFS controller the board boots from */
#define ICE_LUT_KEYS			UL(0x01d4c000)
#define ICE_LUT_KEYS_SIZE		UL(0x00003000)
#define ICE_MAX_KEY_IDX			64

/* Crypto engine BAM (CRYPTO0) */
#define CRYPTO_BAM_BASE			UL(0x01dc4000)
#define CRYPTO_BAM_SIZE			UL(0x00001000)

#include "cdsp_mem_res.h"
#include "hpass_mem_res.h"

#endif /* SECA_TARGET_CONFIG_H */
