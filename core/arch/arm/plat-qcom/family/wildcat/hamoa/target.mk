# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.

# Hamoa (X1E80100) and Purwa (X1P42100): three Oryon clusters of four
# cores, of which Purwa has the first two but keeps the GIC redistributors
# of all three. The cores are numbered cluster * 4 + core from MPIDR Aff2
# and Aff1.
$(call force,CFG_QCOM_ORYON_CORE_POS,y)
$(call force,CFG_TEE_CORE_NB_CORE,12)
$(call force,CFG_CORE_CLUSTER_SHIFT,2)

# OP-TEE and its TA RAM run from the start of the trusted application
# region the X1E80100 device tree reserves (ta, 0xd8600000 + 0x8a00000),
# unused when TF-A and OP-TEE are the secure firmware.
CFG_TZDRAM_START ?= 0xd8600000
CFG_TEE_RAM_VA_SIZE ?= 0x00200000
CFG_TA_RAM_VA_SIZE ?= 0x01c00000

$(call force,CFG_QCOM_CSRNG,y)
$(call force,CFG_WITH_SOFTWARE_PRNG,n)

# The REE FS hash tree of a large object (xtest 6018) does not reliably fit
# in the 64 KiB default core heap.
CFG_CORE_HEAP_SIZE ?= 262144

CFG_DRIVERS_CLK ?= y
CFG_DRIVERS_QCOM_CLK ?= y

CFG_QCOM_PAS_PTA ?= y

ifeq ($(CFG_QCOM_PAS_PTA),y)
$(call force,CFG_QCOM_SMEM,y)
$(call force,CFG_QCOM_CHIPINFO,y)
CFG_IN_TREE_EARLY_TAS += qcom_pas/cff7d191-7ca0-4784-af13-48223b9a4fbe
endif
