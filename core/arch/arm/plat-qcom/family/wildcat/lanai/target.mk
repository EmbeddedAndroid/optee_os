# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.

# One cluster of eight cores with MPIDR MT set: core_pos = MPIDR Aff1.
$(call force,CFG_TEE_CORE_NB_CORE,8)
$(call force,CFG_CORE_CLUSTER_SHIFT,0)

# OP-TEE and its TA RAM take the first 30 MB of the TA area of the TZ
# carve-out, above tz-merged; TF-A loads BL32 there (lanai_qrd BL32_BASE,
# BL32_SIZE). The area follows SM8550; its protection from the normal world
# is not verified on SM8650, so only insecure builds are allowed.
CFG_TZDRAM_START ?= 0xd8800000
CFG_TEE_RAM_VA_SIZE ?= 0x00200000
CFG_TA_RAM_VA_SIZE ?= 0x01c00000

ifneq ($(CFG_INSECURE),y)
$(error lanai: TZDRAM protection is not verified)
endif

$(call force,CFG_QCOM_CSRNG,y)
$(call force,CFG_WITH_SOFTWARE_PRNG,n)

CFG_DRIVERS_CLK ?= y
CFG_DRIVERS_QCOM_CLK ?= y

CFG_QCOM_PAS_PTA ?= y

ifeq ($(CFG_QCOM_PAS_PTA),y)
$(call force,CFG_QCOM_SMEM,y)
$(call force,CFG_QCOM_CHIPINFO,y)
CFG_IN_TREE_EARLY_TAS += qcom_pas/cff7d191-7ca0-4784-af13-48223b9a4fbe
endif
