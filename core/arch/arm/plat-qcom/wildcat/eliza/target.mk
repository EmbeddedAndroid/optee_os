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
# The GPU protected stream (SID 2) on a bank of the GPU SMMU that OP-TEE
# claims from the zap shader start, for buffers the device permissions
# PTA grants to the GPU.
CFG_QCOM_GPU_SECURE_STREAM ?= n
ifeq ($(CFG_QCOM_GPU_SECURE_STREAM),y)
ifneq ($(CFG_QCOM_PAS_GPU)-$(CFG_QCOM_SMMU_DEVPERM),y-y)
$(error CFG_QCOM_GPU_SECURE_STREAM needs CFG_QCOM_PAS_GPU and CFG_QCOM_SMMU_DEVPERM)
endif
# Tables for a 256 MiB window of 4 KiB grants: 128 last-level tables and
# the levels above them
CFG_QCOM_GPU_STREAM_POOL_PAGES ?= 136
# Both SMMU pools no longer fit 2 MiB of dynamic VA next to the stacks
CFG_TEE_DYN_VASPACE_SIZE ?= (3 * 1024 * 1024)
endif

ifeq ($(CFG_QCOM_PAS_PTA),y)
CFG_IN_TREE_EARLY_TAS += qcom_pas/cff7d191-7ca0-4784-af13-48223b9a4fbe
endif
