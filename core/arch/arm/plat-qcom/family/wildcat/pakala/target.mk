# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.

# Two Oryon clusters of six and two cores, numbered cluster * 8 + core
# (positions 0 to 5 and 8 to 9) from MPIDR Aff2 and Aff1.
$(call force,CFG_QCOM_ORYON_CORE_POS,y)
$(call force,CFG_TEE_CORE_NB_CORE,10)
$(call force,CFG_CORE_CLUSTER_SHIFT,3)

# OP-TEE and its TA RAM run from the DDR region the SM8750 device tree
# reserves for the Gunyah OEM VM (oem-vm, 0xf7c00000 + 0x4c00000), which
# is unused when Linux runs at EL2 without Gunyah. The TZ carve-out
# (tz-merged) is too small next to BL31.
CFG_TZDRAM_START ?= 0xf7c00000
CFG_TEE_RAM_VA_SIZE ?= 0x00200000
CFG_TA_RAM_VA_SIZE ?= 0x01c00000

$(call force,CFG_QCOM_CSRNG,y)
$(call force,CFG_WITH_SOFTWARE_PRNG,n)

CFG_CORE_HEAP_SIZE ?= 262144

CFG_DRIVERS_CLK ?= y
CFG_DRIVERS_QCOM_CLK ?= y

CFG_QCOM_PAS_PTA ?= y

ifeq ($(CFG_QCOM_PAS_PTA),y)
$(call force,CFG_QCOM_SMEM,y)
$(call force,CFG_QCOM_CHIPINFO,y)
CFG_IN_TREE_EARLY_TAS += qcom_pas/cff7d191-7ca0-4784-af13-48223b9a4fbe
endif
