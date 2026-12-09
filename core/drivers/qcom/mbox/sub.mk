# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.

srcs-$(CFG_QCOM_MBOX_QMP) += qcom_mbox_qmp.c
srcs-$(CFG_QCOM_MBOX_QMP) += $(QCOM_ARCH_FAMILY)/qcom_mbox_plat.c
