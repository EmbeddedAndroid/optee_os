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
 * Secure mappings: part of the LPASS and Turing control registers (the
 * EFUSE EVB select, the Q6 alternate reset, the AON clock branches, the
 * Turing QACTIVE override) only takes secure accesses, which a non-secure
 * mapping drops without an error.
 */
register_phys_mem(MEM_AREA_IO_SEC, GCC_BASE, GCC_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, LPASS_BASE, LPASS_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TURING_BASE, TURING_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TCSR_MUTEX_BASE, TCSR_MUTEX_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_COMPUTE_BASE,
		  RPMH_PDC_COMPUTE_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, AOSS_CC_RESTART_BASE, AOSS_CC_RESTART_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_AUDIO_BASE, RPMH_PDC_AUDIO_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, LPASS_HOST_LINK_BASE, LPASS_HOST_LINK_SIZE);

static bool setup_done[QCOM_CLKS_MAX];

static const struct qcom_pll_offsets lucid_evo_pll_offsets =
	QCOM_LUCID_EVO_PLL_OFFSETS;

static const struct qcom_pll_config lpass_q6_pll_cfg = {
	.offsets = &lucid_evo_pll_offsets,
	.l_val = LPASS_Q6_PLL_L_VAL,
	.cal_l_val = LPASS_Q6_PLL_L_VAL,
	.pre_div = 1,
	.config_ctl = LPASS_Q6_PLL_CONFIG_CTL,
	.config_ctl_u = LPASS_Q6_PLL_CONFIG_CTL_U,
	.config_ctl_u1 = LPASS_Q6_PLL_CONFIG_CTL_U1,
	.user_ctl = LPASS_Q6_PLL_USER_CTL,
	.user_ctl_u = LPASS_Q6_PLL_USER_CTL_U,
};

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

/*
 * The ADSP QDSP6 runs from its Q6 PLL from the first instruction: lock the
 * PLL, keep its first calibration for later relocks and move the core RCG
 * onto it before the boot FSM starts.
 */
static TEE_Result lpass_q6_clock(vaddr_t lpass)
{
	vaddr_t pll = lpass + LPASS_QDSP6SS_PLL;
	vaddr_t cc = lpass + LPASS_QDSP6SS_CC;
	TEE_Result res = TEE_SUCCESS;
	uint32_t dcoarse = 0;

	io_write32(pll + PLL_TEST_CTL, LPASS_Q6_PLL_TEST_CTL);
	io_write32(pll + PLL_TEST_CTL_U, 0);
	res = qcom_lucidevo_pll_enable(pll, &lpass_q6_pll_cfg);
	if (res)
		return res;

	dcoarse = (io_read32(pll + PLL_STATUS) & PLL_STATUS_DCOARSE_MASK) >> 13;
	io_setbits32(pll + PLL_CONFIG_CTL, PLL_CONFIG_CTL_CAL_BYP);
	io_mask32(pll + PLL_CONFIG_CTL, SHIFT_U32(dcoarse, 13),
		  PLL_CONFIG_CTL_DCOARSE_MASK);
	io_clrbits32(pll + PLL_TEST_CTL, PLL_TEST_CTL_STATUS_EN);

	return qcom_clock_set_rate(cc + LPASS_QDSP6SS_CORE_CFG_RCGR,
				   cc + LPASS_QDSP6SS_CORE_CMD_RCGR,
				   Q6RCG_CFG_VALUE);
}

/*
 * The LPASS path to DDR the Q6 fetches its image over: the LPASS QTB (its
 * SMMU translation buffer) power domain and clocks and the DDRSS SHUB NoC
 * clocks, which OP-TEE votes for and enables itself before the ADSP starts.
 * The LPASS core hardware module is left to the QDSP6, which powers it
 * through its own collapse vote and stops if anything else holds it on.
 */
static void lpass_bus_on(vaddr_t gcc)
{
	static const uint32_t gcc_cbcr[] = {
		GCC_LPASS_AUDIO_QTB_CBCR, GCC_LPASS_QTB_AHB_CBCR,
		GCC_QMIP_LPASS_QTB_AHB_CBCR, GCC_DDRSS_LPASS_SHUB_CBCR,
		GCC_LPASS_AON_NOC_DDRSS_SHUB_CBCR,
		GCC_LPASS_AGGRE_NOC_DDRSS_SHUB_CBCR,
		GCC_LPASS_AGGRE_NOC_MPU_CLIENT_DDRSS_SHUB_CBCR,
		GCC_LPASS_HW_AF_NOC_DDRSS_SHUB_CBCR,
	};

	/*
	 * The QTB power domain is under hardware control and its clock and
	 * power are voteable: vote for both; the domain comes up on demand.
	 */
	io_setbits32(gcc + GCC_HYP_VOTE_LPASS_QTB_CLK, CBCR_BRANCH_ENABLE_BIT);
	io_clrbits32(gcc + GCC_HYP_VOTE_LPASS_QTB_GDS, GDSCR_SW_COLLAPSE);

	/*
	 * Enable only: the DDRSS SHUB clocks run when the LPASS interconnect
	 * vote brings up the DDR subsystem, so they need not be on yet.
	 */
	for (size_t i = 0; i < ARRAY_SIZE(gcc_cbcr); i++)
		io_setbits32(gcc + gcc_cbcr[i], CBCR_BRANCH_ENABLE_BIT);
}

static TEE_Result lpass_setup(void)
{
	vaddr_t gcc = QCOM_IO_VA(GCC_BASE, GCC_SIZE);
	vaddr_t lpass = QCOM_IO_VA(LPASS_BASE, LPASS_SIZE);
	TEE_Result res = TEE_SUCCESS;

	if (!gcc || !lpass)
		return TEE_ERROR_GENERIC;

	res = qcom_clock_enable_cbc(gcc + GCC_CFG_NOC_LPASS_CBCR);
	if (res)
		return res;

	lpass_bus_on(gcc);

	/* The LPI NoC clock is either RCG-gated or needs its branch on. */
	if (io_read32(lpass + LPASS_LPI_NOC_HS_CLK_ENABLE_LOW) & BIT(0)) {
		io_clrbits32(lpass + LPASS_AON_CC_LPI_NOC_HS_CBCR,
			     CBCR_BRANCH_ENABLE_BIT);
	} else {
		res = qcom_clock_enable_cbc(lpass +
					    LPASS_AON_CC_LPI_NOC_HS_CBCR);
		if (res)
			return res;
	}

	res = qcom_clock_enable_cbc(lpass + LPASS_AON_CC_Q6_AXIM_CBCR);
	if (res)
		return res;

	io_setbits32(lpass + LPASS_QDSP6SS_CC + LPASS_QDSP6SS_CORE_CBCR,
		     CBCR_BRANCH_ENABLE_BIT);
	io_write32(lpass + LPASS_RSC_WAIT_EVENT_OVRD_MASK,
		   LPASS_RSC_WAIT_EVENT_OVRD);

	res = qcom_clock_enable_cbc(lpass + LPASS_LPI_TCM_AXIS_HS_CBCR);
	if (res)
		return res;

	for (unsigned int n = 0; n < LPASS_LPI_TCM_BLOCKS; n++)
		io_setbits32(lpass + LPASS_LPI_TCM_BLOCK_CBCR(n),
			     LPASS_LPI_TCM_FORCE_MEM_CORE_ON |
			     CBCR_BRANCH_ENABLE_BIT);

	return lpass_q6_clock(lpass);
}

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
	case QCOM_CLKS_LPASS:
		res = lpass_setup();
		break;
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

static bool gdscr_off(uint32_t val)
{
	return !(val & GDSCR_PWR_ON);
}

static bool gdscr_on(uint32_t val)
{
	return val & GDSCR_PWR_ON;
}

static bool bcr_reset_done(uint32_t val)
{
	return val & BCR_BLK_ARES_COMPLETE;
}

static bool lpicx_accepted(uint32_t val)
{
	return !(val & LPICX_QACCEPTN);
}

static bool q6_halted(uint32_t val)
{
	return val & TCSR_LPASS_HALT_Q6;
}

static bool lpass_all_halted(uint32_t val)
{
	return (val & TCSR_LPASS_HALT_ALL) == TCSR_LPASS_HALT_ALL;
}

static bool island_off(uint32_t val)
{
	return !val;
}

/* Collapse LPASS_CORE_HM, running its core RCG from XO and its PLL idle */
static void lpass_core_hm_collapse(vaddr_t lpass)
{
	int ret = 0;

	if (!(io_read32(lpass + LPASS_CORE_HM_GDSCR) & GDSCR_PWR_ON))
		return;

	if (io_read32(lpass + LPASS_CORE_GDSCR_DEBUG_VOTE) & BIT(0))
		io_write32(lpass + LPASS_CORE_GDSCR_DEBUG_VOTE, 0);
	io_clrbits32(lpass + LPASS_CORE_HM_GDSCR, GDSCR_RETAIN_FF_ENABLE);

	io_clrbits32(lpass + LPASS_CORE_CC_CORE_CFG_RCGR,
		     RCGR_SRC_SEL_MASK | RCGR_SRC_DIV_MASK);
	if (qcom_clock_set_rate(lpass + LPASS_CORE_CC_CORE_CFG_RCGR,
				lpass + LPASS_CORE_CC_CORE_CMD_RCGR,
				io_read32(lpass + LPASS_CORE_CC_CORE_CFG_RCGR)))
		EMSG("LPASS core RCG did not switch to XO");
	io_clrbits32(lpass + LPASS_CORE_CC_DIG_PLL_OPMODE, PLL_OPMODE_MASK);

	io_setbits32(lpass + LPASS_AON_CC_CORE_HM_COLLAPSE_VOTE, BIT(0));
	io_setbits32(lpass + LPASS_CORE_HM_GDSCR, GDSCR_SW_COLLAPSE);
	REG_POLL_TIMEOUT(lpass + LPASS_CORE_HM_GDSCR, 10 * 1000, 10, &ret,
			 gdscr_off);
	if (ret)
		EMSG("LPASS_CORE_HM did not collapse");
}

/* Reset LPASS_AUDIO_HM through its BCR, then collapse it */
static TEE_Result lpass_audio_hm_reset(vaddr_t lpass)
{
	TEE_Result res = TEE_SUCCESS;
	int ret = 0;

	res = qcom_clock_enable_cbc(lpass + LPASS_AON_CC_SLEEP_CBCR);
	if (res)
		return res;

	if (!(io_read32(lpass + LPASS_AON_CC_AUDIO_HM_GDSCR) & GDSCR_PWR_ON)) {
		io_clrbits32(lpass + LPASS_AON_CC_AUDIO_HM_GDSCR,
			     GDSCR_SW_COLLAPSE);
		REG_POLL_TIMEOUT(lpass + LPASS_AON_CC_AUDIO_HM_GDSCR,
				 10 * 1000, 5, &ret, gdscr_on);
		if (ret)
			return TEE_ERROR_TIMEOUT;
	}

	res = qcom_clock_enable_cbc(lpass + LPASS_AON_CC_AUDIO_HM_H_CBCR);
	if (res)
		return res;

	io_setbits32(lpass + LPASS_AON_CC_AUDIO_HM_BCR, BCR_BLK_ARES);
	REG_POLL_TIMEOUT(lpass + LPASS_AON_CC_AUDIO_HM_BCR, 200, 1, &ret,
			 bcr_reset_done);
	if (ret) {
		io_setbits32(lpass + LPASS_AON_CC_AUDIO_HM_BCR,
			     BCR_Q_FORCE_RESET);
		udelay(150);
		io_clrbits32(lpass + LPASS_AON_CC_AUDIO_HM_BCR,
			     BCR_Q_FORCE_RESET);
	}
	io_clrbits32(lpass + LPASS_AON_CC_AUDIO_HM_BCR, BCR_BLK_ARES);
	udelay(250);

	io_clrbits32(lpass + LPASS_AUDIO_CC_PLL_MODE, PLL_MODE_OUTCTRL);
	io_clrbits32(lpass + LPASS_AUDIO_CC_PLL_OPMODE, PLL_OPMODE_MASK);
	io_clrbits32(lpass + LPASS_AUDIO_CC_PLL_MODE, PLL_MODE_RESET_N);
	io_clrbits32(lpass + LPASS_AUDIO_CC_PLL_MODE, PLL_MODE_BYPASSNL);
	io_clrbits32(lpass + LPASS_AUDIO_CC_DIG_PLL_OPMODE, PLL_OPMODE_MASK);

	io_setbits32(lpass + LPASS_AON_CC_AUDIO_HM_GDSCR, GDSCR_SW_COLLAPSE);
	REG_POLL_TIMEOUT(lpass + LPASS_AON_CC_AUDIO_HM_GDSCR, 10 * 1000, 10,
			 &ret, gdscr_off);
	if (ret)
		EMSG("LPASS_AUDIO_HM did not collapse");

	return TEE_SUCCESS;
}

/*
 * Put the ADSP back in reset: collapse the LPASS core and audio hardware
 * modules, isolate the LPASS bus masters and the LPICX NoC, then run the
 * AOSS LPASS restart with the audio PDC and the LPASS host link in sync
 * reset.
 */
static TEE_Result lpass_reset(void)
{
	vaddr_t lpass = QCOM_IO_VA(LPASS_BASE, LPASS_SIZE);
	vaddr_t tcsr = QCOM_IO_VA(TCSR_MUTEX_BASE, TCSR_MUTEX_SIZE);
	vaddr_t pdc = QCOM_IO_VA(RPMH_PDC_AUDIO_BASE, RPMH_PDC_AUDIO_SIZE);
	vaddr_t link = QCOM_IO_VA(LPASS_HOST_LINK_BASE, LPASS_HOST_LINK_SIZE);
	vaddr_t aoss = QCOM_IO_VA(AOSS_CC_RESTART_BASE, AOSS_CC_RESTART_SIZE);
	TEE_Result res = TEE_SUCCESS;
	int ret = 0;

	if (!lpass || !tcsr || !pdc || !link || !aoss)
		return TEE_ERROR_GENERIC;

	lpass_core_hm_collapse(lpass);
	io_clrbits32(lpass + LPASS_CORE_GDSCR_DEBUG_VOTE, BIT(0));
	io_clrbits32(lpass + LPASS_CORE_HM_GDSCR, GDSCR_RETAIN_FF_ENABLE);

	/* An LPI island has to be left before the audio module can reset */
	if (io_read32(lpass + LPASS_LPI_HM_ISLAND_MODE_STATUS)) {
		io_setbits32(lpass + LPASS_PDC_HM_GDS_OVERRIDE_CTRL,
			     PDC_HM_GDS_SW_OVERRIDE);
		REG_POLL_TIMEOUT(lpass + LPASS_LPI_HM_ISLAND_MODE_STATUS, 500,
				 1, &ret, island_off);
	}
	/*
	 * A failure from here on is reported, but the DSP is still halted
	 * and the subsystem restarted: it is stopped either way.
	 */
	if (io_read32(lpass + LPASS_LPI_HM_ISLAND_MODE_STATUS)) {
		EMSG("LPASS LPI island did not exit");
	} else {
		res = lpass_audio_hm_reset(lpass);
		if (res)
			EMSG("LPASS_AUDIO_HM reset failed: %#"PRIx32, res);
	}

	io_write32(lpass + LPASS_QDSP6SS + QDSP6SS_RET_CFG,
		   QDSP6SS_RET_CFG_RET_ARES_ENA |
		   QDSP6SS_RET_CFG_NRET_ARES_ENA);
	io_setbits32(lpass + LPASS_ALT_RESET_Q6SS, BIT(0));

	io_write32(tcsr + TCSR_LPASS_HALTREQ, TCSR_LPASS_HALT_Q6);
	REG_POLL_TIMEOUT(tcsr + TCSR_LPASS_HALTACK, Q6_HALT_ACK_TIMEOUT_US, 5,
			 &ret, q6_halted);
	if (ret)
		EMSG("ADSP halt not acknowledged");
	io_write32(tcsr + TCSR_LPASS_HALTREQ, TCSR_LPASS_HALT_ALL);
	REG_POLL_TIMEOUT(tcsr + TCSR_LPASS_HALTACK, 500, 5, &ret,
			 lpass_all_halted);
	if (ret)
		DMSG("LPASS bus masters halt acknowledged %#"PRIx32,
		     io_read32(tcsr + TCSR_LPASS_HALTACK));

	io_write32(tcsr + TCSR_LPASS_LPICX_QREQN, 0);
	REG_POLL_TIMEOUT(tcsr + TCSR_LPASS_LPICX_QACCEPTN, 500, 5, &ret,
			 lpicx_accepted);
	if (ret &&
	    (io_read32(tcsr + TCSR_LPASS_LPICX_QACCEPTN) & LPICX_QDENY)) {
		io_write32(tcsr + TCSR_LPASS_LPICX_QREQN, LPICX_QREQN_RUN);
		udelay(10);
		io_write32(tcsr + TCSR_LPASS_LPICX_QREQN, 0);
		REG_POLL_TIMEOUT(tcsr + TCSR_LPASS_LPICX_QACCEPTN, 500, 5,
				 &ret, lpicx_accepted);
	}
	if (ret)
		EMSG("LPASS LPICX NoC isolation not accepted");

	io_setbits32(link, LPASS_SYNC_REQ_CHL_RSIDE);
	io_setbits32(pdc, BIT(0));
	mdelay(10);
	io_write32(aoss + AOSS_CC_LPASS_RESTART, 1);
	udelay(200);
	io_setbits32(link, LPASS_SYNC_RSP_CHL_WSIDE);
	udelay(1);
	io_clrbits32(link, LPASS_SYNC_RSP_CHL_WSIDE);
	io_clrbits32(pdc, BIT(0));

	io_write32(tcsr + TCSR_LPASS_HALTREQ, 0);
	io_write32(tcsr + TCSR_LPASS_LPICX_QREQN, LPICX_QREQN_RUN);
	io_write32(aoss + AOSS_CC_LPASS_RESTART, 0);
	udelay(200);
	io_clrbits32(link, LPASS_SYNC_REQ_CHL_RSIDE);
	io_clrbits32(lpass + LPASS_PDC_HM_GDS_OVERRIDE_CTRL,
		     PDC_HM_GDS_SW_OVERRIDE);
	udelay(100);

	return TEE_SUCCESS;
}

TEE_Result qcom_clock_pas_reset(enum qcom_clk_group group)
{
	TEE_Result res = TEE_SUCCESS;

	if (group >= QCOM_CLKS_MAX)
		return TEE_ERROR_BAD_PARAMETERS;

	if (group == QCOM_CLKS_TURING)
		res = turing_reset();
	else if (group == QCOM_CLKS_LPASS)
		res = lpass_reset();

	setup_done[group] = false;

	return res;
}
