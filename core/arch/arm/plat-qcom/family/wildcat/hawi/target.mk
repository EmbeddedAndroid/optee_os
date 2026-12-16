# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.

# One Oryon cluster of eight cores, MPIDR Aff1 0..7 and Aff2 0: with no
# cluster shift the generic code gives core_pos = MPIDR Aff1.
$(call force,CFG_TEE_CORE_NB_CORE,8)
$(call force,CFG_CORE_CLUSTER_SHIFT,0)

# The GIC and DDR come from an embedded DT: the FF-A manifest, the only
# other DT the core gets, does not describe the SoC.
$(call force,CFG_EMBED_DTB,y)
CFG_EMBED_DTB_SOURCE_FILE ?= qcom/hawi-mtp.dts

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
