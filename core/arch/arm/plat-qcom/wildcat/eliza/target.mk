# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.

# Qualcomm Eliza (SM7750) platform configuration: one DynamIQ cluster of
# eight cores, MPIDR Aff1 0..7 (core_pos = cluster * 6 + core = Aff1).

$(call force,CFG_TEE_CORE_NB_CORE,8)

# OP-TEE and its TA RAM run from the DDR region the SM7750 device tree
# reserves for the Gunyah OEM VM (oem-vm, 0xf7c00000 + 0x4c00000), which
# is unused when Linux runs at EL2 without Gunyah. TF-A loads BL32 there.
CFG_TZDRAM_START ?= 0xf7c00000
CFG_TEE_RAM_VA_SIZE ?= 0x00200000
CFG_TA_RAM_VA_SIZE ?= 0x01c00000

# No access control protects TZDRAM on Eliza yet (neither OP-TEE nor
# TF-A programs one), so the normal world can read and write it.
ifneq ($(CFG_INSECURE),y)
$(error Eliza: TZDRAM is not protected, CFG_INSECURE=n is not supported)
endif

# Random numbers and the core ASLR seed come from the TZ PRNG.
$(call force,CFG_QCOM_CSRNG,y)
$(call force,CFG_WITH_SOFTWARE_PRNG,n)

# The secure streams of the codec and the camera, parked at boot and
# mapped per buffer through the device permissions PTA
ifeq ($(CFG_CORE_DYN_PROTMEM),y)
CFG_QCOM_SMMU_DEVPERM ?= y
endif
ifeq ($(CFG_QCOM_SMMU_DEVPERM),y)
CFG_EMBED_DTB_SOURCE_FILE ?= qcom-eliza.dts
endif

# The display may read protected buffers on its secure stream. Its stream
# is parked either way. Off by default: the grant trusts the host not to
# read the pixels back through display writeback or the CRC block, which
# nothing here prevents (design D1/S6, open).
CFG_QCOM_DEVPERM_DISPLAY ?= n

CFG_DRIVERS_CLK ?= y
CFG_DRIVERS_QCOM_CLK ?= y

CFG_QCOM_PAS_PTA ?= y

# OP-TEE programs the stage 2 of the ADSP, CDSP and iris firmware streams
# on apps_smmu itself, directly above the secure device streams (the host
# DT then carries none of their iommus).
CFG_QCOM_PAS_FW_SMMU ?= n

# The camera ICP can be left out of the PAS pseudo-TA.
CFG_QCOM_PAS_CAMERA ?= y

# The GPU zap shader (PAS ID 13), needed for GPU secure mode.
CFG_QCOM_PAS_GPU ?= n

ifeq ($(CFG_QCOM_PAS_PTA),y)
CFG_IN_TREE_EARLY_TAS += qcom_pas/cff7d191-7ca0-4784-af13-48223b9a4fbe
endif
