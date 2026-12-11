# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.

# Qualcomm Hawi (SM8975) platform configuration: one Oryon cluster of
# eight cores, MPIDR Aff1 0..7 (core_pos = cluster * 6 + core = Aff1).

$(call force,CFG_TEE_CORE_NB_CORE,8)

# FF-A by default: OP-TEE is the S-EL1 SPMC behind the TF-A SPMD.
CFG_CORE_SEL1_SPMC ?= y

# OP-TEE and its TA RAM run from the TA region of the TZ carve-out the
# stock boot firmware leaves out of the OS memory map (from 0xd8800000),
# unused when TF-A and OP-TEE replace the stock secure world. TF-A loads
# BL32 there.
CFG_TZDRAM_START ?= 0xd8800000
CFG_TEE_RAM_VA_SIZE ?= 0x00200000
CFG_TA_RAM_VA_SIZE ?= 0x01e00000

# Take random numbers from the TZ PRNG instead of the software PRNG.
$(call force,CFG_QCOM_CSRNG,y)
CFG_WITH_SOFTWARE_PRNG ?= n

CFG_DRIVERS_CLK ?= y
CFG_DRIVERS_QCOM_CLK ?= y

CFG_QCOM_PAS_PTA ?= y

ifeq ($(CFG_QCOM_PAS_PTA),y)
CFG_IN_TREE_EARLY_TAS += qcom_pas/cff7d191-7ca0-4784-af13-48223b9a4fbe
endif
