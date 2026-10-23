// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/clk.h>
#include <drivers/clk_qcom.h>
#include <drivers/qcom/clk/clk_pas.h>
#include <drivers/qcom_qdsp6ss.h>
#include <io.h>
#include <kernel/delay.h>
#include <mm/core_memprot.h>
#include <mm/core_mmu.h>
#include <platform_config.h>
#include <stdint.h>
#include <trace.h>

#include "clock_group.h"

/*
 * Secure mappings: part of the Turing control registers (the QACTIVE
 * override, the CENG control) only takes secure accesses, which a
 * non-secure mapping drops without an error.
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
	.cal_l_val = TURING_Q6_PLL_CAL_L_VAL,
	.pre_div = 1,
	.config_ctl = TURING_Q6_PLL_CONFIG_CTL,
	.config_ctl_u = TURING_Q6_PLL_CONFIG_CTL_U,
	.config_ctl_u1 = TURING_Q6_PLL_CONFIG_CTL_U1,
	.user_ctl = TURING_Q6_PLL_USER_CTL,
	.user_ctl_u = TURING_Q6_PLL_USER_CTL_U,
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

	io_setbits32(turing + TURING_NSPAUX_GDSCR, GDSCR_HW_CONTROL);
	io_setbits32(turing + TURING_Q6SS_Q6_AXIM_CBCR, CBCR_HW_CTL_ENABLE_BIT);
	/* NoC clock SW-voted: its hardware clock-on glitches */
	io_setbits32(turing + TURING_NSPNOC_CBCR, CBCR_BRANCH_ENABLE_BIT);

	res = qcom_clock_enable_cbc(turing + TURING_Q6SS_AHBS_AON_CBCR);
	if (res)
		return res;

	io_setbits32(turing + TURING_QDSP6SS_CC + TURING_QDSP6SS_CORE_CBCR,
		     CBCR_BRANCH_ENABLE_BIT);

	/* A hardware erratum: CENG QACTIVE override off, core CGC disabled */
	io_clrbits32(turing + TURING_Q6_AXIM_QACTIVE_OVERRIDE, CENG_QACTIVE_EN);
	io_setbits32(turing + TURING_CENG_CTRL, CENG_CORE_CGC_DIS);
	dsb();

	return TEE_SUCCESS;
}

/*
 * The NSP Q6 PLL is reachable only once the boot FSM is done; the core
 * starts after it, so that the firmware never reprograms a PLL being set up
 * here.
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

	io_write32(turing + TURING_QDSP6SS + QDSP6SS_RET_CFG, 0);
	qcom_qdsp6ss_core_start(turing + TURING_QDSP6SS);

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

static bool cbcr_clk_off(uint32_t val)
{
	return val & CBCR_BRANCH_OFF_BIT;
}

/*
 * Halt the CDSP bus master, then put the subsystem back in reset through the
 * AOSS compute restart with the compute PDC in sync reset. The clocks of the
 * flops the restart reaches are stopped first, as a hardware erratum
 * requires.
 */
static TEE_Result turing_reset(void)
{
	vaddr_t gcc = QCOM_IO_VA(GCC_BASE, GCC_SIZE);
	vaddr_t turing = QCOM_IO_VA(TURING_BASE, TURING_SIZE);
	vaddr_t tcsr = QCOM_IO_VA(TCSR_MUTEX_BASE, TCSR_MUTEX_SIZE);
	vaddr_t pdc = QCOM_IO_VA(RPMH_PDC_COMPUTE_BASE, RPMH_PDC_COMPUTE_SIZE);
	vaddr_t aoss = QCOM_IO_VA(AOSS_CC_RESTART_BASE, AOSS_CC_RESTART_SIZE);
	static const uint32_t stop_cbcr[] = {
		TURING_QDSP6SS_CC + TURING_QDSP6SS_CORE_CBCR,
		TURING_QDSP6SS_SLPGEN_CBCR, TURING_QDSP6SS_L2MEM_SLPGEN_CBCR,
		TURING_QDSP6SS_L2ITCM_SLPGEN_CBCR,
		TURING_QDSP6SS_L2VTCM_SLPGEN_CBCR, TURING_QDSP6SS_MON_CBCR,
	};
	TEE_Result res = TEE_SUCCESS;
	int ret = 0;

	if (!gcc || !turing || !tcsr || !pdc || !aoss)
		return TEE_ERROR_GENERIC;

	io_clrbits32(gcc + GCC_TURING_CFG_AHB_CBCR, CBCR_BRANCH_ENABLE_BIT);

	if ((io_read32(tcsr + TCSR_TURING_PWR_ON) & BIT(0)) &&
	    (!(io_read32(tcsr + TCSR_TURING_MASTER_IDLE) & BIT(0)) ||
	     !(io_read32(tcsr + TCSR_TURING_IL1_MASTER_IDLE) & BIT(0))) &&
	    qcom_q6_halt(tcsr + TCSR_TURING_HALTREQ,
			 tcsr + TCSR_TURING_HALTACK))
		EMSG("CDSP bus master halt not acknowledged");

	io_setbits32(pdc, BIT(0));

	/* A failure is reported; the restart below still resets the CDSP */
	res = qcom_clock_enable_cbc(gcc + GCC_TURING_CFG_AHB_CBCR);
	if (!res)
		res = qcom_clock_enable_cbc(turing + TURING_WRAPPER_AON_CBCR);
	if (!res)
		res = qcom_clock_enable_cbc(turing + TURING_Q6SS_AHBS_AON_CBCR);
	if (res)
		EMSG("CDSP AHB clocks did not start");

	io_clrbits32(turing + TURING_QDSP6SS_MXU_CORE_CMD_RCGR,
		     CMD_RCGR_ROOT_EN);
	io_setbits32(turing + TURING_QDSP6SS_MXU_CORE_CBCR, CBCR_CLK_DIS);
	io_clrbits32(turing + TURING_QDSP6SS_CC + TURING_QDSP6SS_CORE_CMD_RCGR,
		     CMD_RCGR_ROOT_EN);
	for (size_t i = 0; i < ARRAY_SIZE(stop_cbcr); i++)
		io_setbits32(turing + stop_cbcr[i], CBCR_CLK_DIS);
	io_mask32(turing + TURING_QDSP6SS_DEBUG_MUX_MUXR, 0xff, 0xff);
	io_write32(turing + TURING_QDSP6SS_MXU_ACD_GFMUX_CFG, 0);
	io_write32(turing + TURING_QDSP6SS_ACD_GFMUX_CFG, 0);
	io_setbits32(turing + TURING_Q6SS_AHBM_AON_CBCR, CBCR_CLK_DIS);
	io_setbits32(turing + TURING_Q6SS_AHBS_AON_CBCR, CBCR_CLK_DIS);
	REG_POLL_TIMEOUT(turing + TURING_Q6SS_AHBM_AON_CBCR,
			 QCOM_CLK_POLL_TIMEOUT_US, QCOM_CLK_POLL_DELAY_US, &ret,
			 cbcr_clk_off);
	if (!ret)
		REG_POLL_TIMEOUT(turing + TURING_Q6SS_AHBS_AON_CBCR,
				 QCOM_CLK_POLL_TIMEOUT_US,
				 QCOM_CLK_POLL_DELAY_US, &ret, cbcr_clk_off);
	if (ret)
		EMSG("CDSP AHB clocks did not stop");

	io_write32(aoss + AOSS_CC_COMPUTESS_RESTART, 1);
	udelay(200);
	io_clrbits32(tcsr + TCSR_TURING_HALTREQ, Q6_HALT_BIT);
	mdelay(10);
	io_clrbits32(pdc, BIT(0));
	io_write32(aoss + AOSS_CC_COMPUTESS_RESTART, 0);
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
