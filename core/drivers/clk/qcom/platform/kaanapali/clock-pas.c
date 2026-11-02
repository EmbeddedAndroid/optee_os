// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/clk.h>
#include <drivers/clk_qcom.h>
#include <drivers/qcom/clk/clk_pas.h>
#include <io.h>
#include <kernel/delay.h>
#include <mm/core_memprot.h>
#include <mm/core_mmu.h>
#include <platform_config.h>
#include <stdint.h>
#include <trace.h>

#include "clock_group.h"

/*
 * Secure mappings, as the PAS core maps the Turing window: a secure access
 * also reaches the registers an XPU keeps from the non-secure world.
 */
register_phys_mem(MEM_AREA_IO_SEC, GCC_BASE, GCC_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TURING_BASE, TURING_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TCSR_MUTEX_BASE, TCSR_MUTEX_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_COMPUTE_BASE,
		  RPMH_PDC_COMPUTE_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, AOSS_CC_RESTART_BASE, AOSS_CC_RESTART_SIZE);

static bool setup_done[QCOM_CLKS_MAX];

static const struct qcom_pll_offsets lucid_evo_pll_offsets =
	QCOM_LUCID_EVO_PLL_OFFSETS;

static const struct qcom_pll_config turing_q6_pll_cfg = {
	.offsets = &lucid_evo_pll_offsets,
	.l_val = TURING_Q6_PLL_L_VAL,
	.cal_l_val = Q6_PLL_CAL_L_VAL,
	.pre_div = 1,
	.config_ctl = Q6_PLL_CONFIG_CTL,
	.config_ctl_u = Q6_PLL_CONFIG_CTL_U,
	.config_ctl_u1 = Q6_PLL_CONFIG_CTL_U1,
	.user_ctl = Q6_PLL_USER_CTL,
	.user_ctl_u = Q6_PLL_USER_CTL_U,
};

static TEE_Result turing_setup(void)
{
	vaddr_t gcc = QCOM_IO_VA(GCC_BASE, GCC_SIZE);
	vaddr_t turing = QCOM_IO_VA(TURING_BASE, TURING_SIZE);
	TEE_Result res = TEE_SUCCESS;

	if (!gcc || !turing)
		return TEE_ERROR_GENERIC;

	res = qcom_clock_enable_cbc(gcc + GCC_TURING_CFG_AHB_CBCR);
	if (res)
		return res;

	/* NSP_AUX powers up under hardware control before the Q6 boots */
	io_setbits32(turing + TURING_NSPAUX_GDSCR, GDSCR_HW_CONTROL);
	/* NoC clock SW-voted: its hardware clock-on glitches */
	io_setbits32(turing + TURING_NSPNOC_CBCR, CBCR_BRANCH_ENABLE_BIT);

	res = qcom_clock_enable_cbc(turing + TURING_Q6SS_AHBS_AON_CBCR);
	if (res)
		return res;
	dsb();

	return TEE_SUCCESS;
}

/*
 * Lock the NSP Q6 PLL and move the core RCG onto it: the PAS code runs this
 * while the boot FSM waits at its auto-break, before the core runs.
 */
static TEE_Result turing_start(void)
{
	vaddr_t turing = QCOM_IO_VA(TURING_BASE, TURING_SIZE);
	vaddr_t cc = turing + TURING_QDSP6SS_CC;
	TEE_Result res = TEE_SUCCESS;

	if (!turing)
		return TEE_ERROR_GENERIC;

	res = qcom_lucidevo_pll_enable(turing + TURING_QDSP6SS_PLL,
				       &turing_q6_pll_cfg);
	if (res)
		return res;

	res = qcom_clock_set_rate(cc + TURING_QDSP6SS_CORE_CFG_RCGR,
				  cc + TURING_QDSP6SS_CORE_CMD_RCGR,
				  Q6RCG_CFG_VALUE);
	if (res)
		return res;
	udelay(5);

	return TEE_SUCCESS;
}

TEE_Result qcom_clock_enable_pas(enum qcom_clk_group group)
{
	TEE_Result res = TEE_ERROR_BAD_PARAMETERS;

	if (group >= QCOM_CLKS_MAX)
		return res;
	/* The DTB stage sets the clocks up; the image stage finds them on. */
	if (setup_done[group])
		return TEE_SUCCESS;

	switch (group) {
	case QCOM_CLKS_TURING:
		res = turing_setup();
		break;
	default:
		EMSG("Unsupported clock group %d", group);
		return TEE_ERROR_BAD_PARAMETERS;
	}

	if (res)
		EMSG("Clock group %d setup failed: %#"PRIx32, group, res);
	else
		setup_done[group] = true;

	return res;
}

TEE_Result qcom_clock_enable_pas_processor(enum qcom_clk_group group)
{
	if (group == QCOM_CLKS_TURING)
		return turing_start();

	return TEE_SUCCESS;
}

static bool bit0_set(uint32_t val)
{
	return val & BIT(0);
}

/*
 * Stop the clocks of the VAPSS bus masters (the NSP HCP and VMA engines and
 * the UBWC DMA) when their power domain is on, so that nothing is in flight
 * through them when the subsystem restarts.
 */
static void turing_vapss_halt(vaddr_t turing)
{
	static const uint32_t ahbs_cbcr[] = {
		TURING_VAPSS_VMA_AHBS_CBCR, TURING_VAPSS_HCP_AHBS_CBCR,
		TURING_UBWCD_AHBS_CBCR,
	};

	if (io_read32(turing + TURING_VAPSS_GDSR) & VAPSS_GDS_HW_STATE_MASK)
		return;

	for (size_t i = 0; i < ARRAY_SIZE(ahbs_cbcr); i++) {
		if (qcom_clock_enable_cbc(turing + ahbs_cbcr[i])) {
			EMSG("VAPSS AHB clock %#"PRIx32" did not start",
			     ahbs_cbcr[i]);
			return;
		}
	}

	io_setbits32(turing + TURING_HCP_TBF_CORE_CFG1,
		     TBF_CORE_FORCE_CLK_HALT);
	io_setbits32(turing + TURING_VMA_IF_CLK_CFG,
		     VMA_IF_FORCE_CLK_HALT | HQV_FORCE_CLK_HALT);
	io_setbits32(turing + TURING_UBWCDMA_SEC_CLK_GATING,
		     UBWCDMA_CLK_DISABLE);
}

/*
 * Halt the CDSP and VAPSS bus masters, then put the subsystem back in reset
 * through the AOSS compute restart, with the compute PDC in sync reset, the
 * Turing configuration bus disconnected and the alternate reset bypassed so
 * that the restart reaches the whole subsystem. A step that fails is
 * reported and the restart runs anyway.
 */
static TEE_Result turing_reset(void)
{
	vaddr_t gcc = QCOM_IO_VA(GCC_BASE, GCC_SIZE);
	vaddr_t turing = QCOM_IO_VA(TURING_BASE, TURING_SIZE);
	vaddr_t tcsr = QCOM_IO_VA(TCSR_MUTEX_BASE, TCSR_MUTEX_SIZE);
	vaddr_t pdc = QCOM_IO_VA(RPMH_PDC_COMPUTE_BASE, RPMH_PDC_COMPUTE_SIZE);
	vaddr_t aoss = QCOM_IO_VA(AOSS_CC_RESTART_BASE, AOSS_CC_RESTART_SIZE);
	uint32_t cfg_ahb = 0;
	int ret = 0;

	if (!gcc || !turing || !tcsr || !pdc || !aoss)
		return TEE_ERROR_GENERIC;

	if ((io_read32(tcsr + TCSR_TURING_PWR_ON) & BIT(0)) &&
	    qcom_q6_halt(tcsr + TCSR_TURING_HALTREQ,
			 tcsr + TCSR_TURING_HALTACK))
		EMSG("CDSP bus master halt not acknowledged");
	turing_vapss_halt(turing);

	io_setbits32(turing + TURING_ALT_RESET_CTL, ALT_ARES_BYPASS);
	cfg_ahb = io_read32(gcc + GCC_TURING_CFG_AHB_CBCR) &
		  CBCR_BRANCH_ENABLE_BIT;
	io_setbits32(pdc, BIT(0));
	io_clrbits32(gcc + GCC_TURING_CFG_AHB_CBCR, CBCR_BRANCH_ENABLE_BIT);

	io_write32(aoss + AOSS_CC_COMPUTESS_RESTART, 1);
	udelay(200);
	io_clrbits32(tcsr + TCSR_TURING_HALTREQ, Q6_HALT_BIT);
	mdelay(10);
	io_clrbits32(pdc, BIT(0));
	io_write32(aoss + AOSS_CC_COMPUTESS_RESTART, 0);

	REG_POLL_TIMEOUT(tcsr + TCSR_TURING_MASTER_IDLE, Q6_HALT_ACK_TIMEOUT_US,
			 5, &ret, bit0_set);
	if (!ret)
		REG_POLL_TIMEOUT(tcsr + TCSR_TURING_IL1_MASTER_IDLE,
				 Q6_HALT_ACK_TIMEOUT_US, 5, &ret, bit0_set);
	if (ret)
		EMSG("CDSP bus master not idle after the restart");

	io_setbits32(gcc + GCC_TURING_CFG_AHB_CBCR, cfg_ahb);
	io_clrbits32(turing + TURING_ALT_RESET_CTL, ALT_ARES_BYPASS);
	dsb();
	udelay(200);

	return TEE_SUCCESS;
}

TEE_Result qcom_clock_pas_reset(enum qcom_clk_group group)
{
	TEE_Result res = TEE_SUCCESS;

	if (group >= QCOM_CLKS_MAX)
		return TEE_ERROR_BAD_PARAMETERS;

	if (group == QCOM_CLKS_TURING)
		res = turing_reset();

	setup_done[group] = false;

	return res;
}
