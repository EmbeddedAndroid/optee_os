# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.

# Glymur: three Oryon clusters of six cores, Mahua: the first two of them.
# The cores are numbered cluster * 8 + core (positions 0 to 5, 8 to 13
# and, on Glymur, 16 to 21) from MPIDR Aff2 and Aff1.
$(call force,CFG_QCOM_ORYON_CORE_POS,y)
ifeq ($(PLATFORM_FLAVOR),mahua)
$(call force,CFG_TEE_CORE_NB_CORE,14)
else
$(call force,CFG_TEE_CORE_NB_CORE,22)
endif
$(call force,CFG_CORE_CLUSTER_SHIFT,3)

# OP-TEE and its TA RAM run from the TZ part of the DDR carve-out the boot
# firmware keeps from the OS (0xd7400000 up to the DRAM tag area at
# 0xd9400000), unused when TF-A and OP-TEE are the secure firmware.
CFG_TZDRAM_START ?= 0xd7400000
CFG_TEE_RAM_VA_SIZE ?= 0x00200000
CFG_TA_RAM_VA_SIZE ?= 0x01e00000

$(call force,CFG_QCOM_CSRNG,y)
$(call force,CFG_WITH_SOFTWARE_PRNG,n)

# xtest regression_6018 (a large REE FS object) runs out of core heap with
# the 64 KiB default.
CFG_CORE_HEAP_SIZE ?= 262144

CFG_DRIVERS_CLK ?= y
CFG_DRIVERS_QCOM_CLK ?= y

CFG_QCOM_PAS_PTA ?= y

ifeq ($(CFG_QCOM_PAS_PTA),y)
$(call force,CFG_QCOM_SMEM,y)
$(call force,CFG_QCOM_CHIPINFO,y)
CFG_IN_TREE_EARLY_TAS += qcom_pas/cff7d191-7ca0-4784-af13-48223b9a4fbe
endif
