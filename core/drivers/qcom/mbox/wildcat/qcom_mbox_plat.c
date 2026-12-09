// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * The QMP link to the TME on Wildcat SoCs
 */

#include <drivers/mailbox_controller.h>
#include <drivers/qcom/mbox/qcom_mbox.h>
#include <initcall.h>
#include <inttypes.h>
#include <mm/core_memprot.h>
#include <platform_config.h>
#include <tee_api_types.h>
#include <trace.h>
#include <util.h>

#include "../qcom_mbox_qmp.h"

register_phys_mem_pgdir(MEM_AREA_IO_SEC, TME_QMP_MBOX_BASE, TME_QMP_MBOX_SIZE);
register_phys_mem_pgdir(MEM_AREA_IO_SEC, TME_QMP_SIGNAL_REG,
			sizeof(uint32_t));

static struct qcom_mbox_qmp_config tme_qmp_cfg;
static struct qcom_mbox_qmp_priv tme_qmp_priv;

/* The framework keeps a pointer to the descriptor */
static const struct mbox_controller_desc tme_qmp_desc = {
	.ops = &qcom_mbox_qmp_ops,
	.priv = &tme_qmp_priv,
};

static struct mbox_controller *tme_qmp_controller;

static TEE_Result plat_qcom_mbox_init(void)
{
	vaddr_t desc = 0;
	vaddr_t signal = 0;

	desc = core_mmu_get_va(TME_QMP_MBOX_BASE, MEM_AREA_IO_SEC,
			       TME_QMP_MBOX_SIZE);
	signal = core_mmu_get_va(TME_QMP_SIGNAL_REG, MEM_AREA_IO_SEC,
				 sizeof(uint32_t));
	if (!desc || !signal) {
		EMSG("mbox_plat: cannot map the TME mailbox");
		return TEE_ERROR_GENERIC;
	}

	tme_qmp_cfg.desc_base = desc;
	tme_qmp_cfg.shared_size = TME_QMP_MBOX_SIZE;
	tme_qmp_cfg.signal_reg = signal;
	tme_qmp_cfg.signal_value = TME_QMP_SIGNAL_VALUE;
	tme_qmp_priv.cfg = &tme_qmp_cfg;

	return mbox_controller_register(&tme_qmp_controller, &tme_qmp_desc);
}

struct mbox_controller *qcom_mbox_get_controller(void)
{
	return tme_qmp_controller;
}

early_init(plat_qcom_mbox_init);
