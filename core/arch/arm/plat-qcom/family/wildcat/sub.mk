# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.

# Targets whose cores are numbered (cluster << CFG_CORE_CLUSTER_SHIFT) + core
# from MPIDR Aff2 and Aff1
subdirs-$(CFG_QCOM_ORYON_CORE_POS) += oryon
subdirs-y += $(PLATFORM_FLAVOR)
