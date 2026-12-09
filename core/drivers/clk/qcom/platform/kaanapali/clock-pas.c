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
 * Secure mappings, as the PAS core maps the LPASS and Turing windows: a
 * secure access also reaches the registers an XPU keeps from the non-secure
 * world.
 */
register_phys_mem(MEM_AREA_IO_SEC, GCC_BASE, GCC_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, LPASS_BASE, LPASS_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TURING_BASE, TURING_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TCSR_MUTEX_BASE, TCSR_MUTEX_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_AUDIO_BASE, RPMH_PDC_AUDIO_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_COMPUTE_BASE,
		  RPMH_PDC_COMPUTE_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, AOSS_CC_RESTART_BASE, AOSS_CC_RESTART_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, LPASS_HOST_LINK_BASE, LPASS_HOST_LINK_SIZE);

static bool setup_done[QCOM_CLKS_MAX];

static const struct qcom_pll_offsets lucid_evo_pll_offsets =
	QCOM_LUCID_EVO_PLL_OFFSETS;

static const struct qcom_pll_config lpass_q6_pll_cfg = {
	.offsets = &lucid_evo_pll_offsets,
	.l_val = LPASS_Q6_PLL_L_VAL,
	.cal_l_val = Q6_PLL_CAL_L_VAL,
	.pre_div = 1,
	.config_ctl = Q6_PLL_CONFIG_CTL,
	.config_ctl_u = Q6_PLL_CONFIG_CTL_U,
	.config_ctl_u1 = Q6_PLL_CONFIG_CTL_U1,
	.user_ctl = Q6_PLL_USER_CTL,
	.user_ctl_u = Q6_PLL_USER_CTL_U,
};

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

static bool sregr_idle(uint32_t val)
{
	return !(val & SREGR_PSCBC_FSM_STATUS_MASK);
}

/*
 * The LPASS path to DDR the Q6 fetches its image over: the LPASS QTB (its
 * SMMU translation buffer) power domain and clocks and the DDRSS SHUB NoC
 * clocks, which OP-TEE votes for and enables itself before the ADSP starts.
 * The LPASS core hardware module is left to the QDSP6, which powers it
 * through its own collapse vote.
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

	/* The QTB power domain comes up on demand once voted for */
	io_setbits32(gcc + GCC_HYP_VOTE_LPASS_QTB_CLK, CBCR_BRANCH_ENABLE_BIT);
	io_clrbits32(gcc + GCC_HYP_VOTE_LPASS_QTB_GDS, GDSCR_SW_COLLAPSE);

	/* The DDRSS SHUB clocks run once the LPASS interconnect vote is in */
	for (size_t i = 0; i < ARRAY_SIZE(gcc_cbcr); i++)
		io_setbits32(gcc + gcc_cbcr[i], CBCR_BRANCH_ENABLE_BIT);
}

/*
 * The ADSP QDSP6 runs from its Q6 PLL from the first instruction: the PLL,
 * the core RCG and the core clock are set up before the boot FSM runs.
 */
static TEE_Result lpass_setup(void)
{
	vaddr_t gcc = QCOM_IO_VA(GCC_BASE, GCC_SIZE);
	vaddr_t lpass = QCOM_IO_VA(LPASS_BASE, LPASS_SIZE);
	vaddr_t cc = lpass + LPASS_QDSP6SS_CC;
	TEE_Result res = TEE_SUCCESS;
	unsigned int n = 0;
	int ret = 0;

	if (!gcc || !lpass)
		return TEE_ERROR_GENERIC;

	res = qcom_clock_enable_cbc(gcc + GCC_CFG_NOC_LPASS_CBCR);
	if (res)
		return res;

	lpass_bus_on(gcc);

	/* The LPI NoC clock is either RCG-gated or needs its branch on */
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

	io_setbits32(cc + LPASS_QDSP6SS_CORE_CBCR, CBCR_BRANCH_ENABLE_BIT);
	io_write32(lpass + LPASS_RSC_WAIT_EVENT_OVRD_MASK,
		   LPASS_RSC_WAIT_EVENT_OVRD);

	res = qcom_clock_enable_cbc(lpass + LPASS_LPI_TCM_AXIS_HS_CBCR);
	if (res)
		return res;

	for (n = 0; n < LPASS_LPI_TCM_USED_BLOCKS; n++)
		io_setbits32(lpass + LPASS_LPI_TCM_BLOCK_CBCR(n),
			     CBCR_BRANCH_ENABLE_BIT);
	for (; n < LPASS_LPI_TCM_BLOCKS; n++) {
		io_setbits32(lpass + LPASS_LPI_TCM_BLOCK_SREGR(n),
			     SREGR_SW_CTRL_PWR_DOWN);
		REG_POLL_TIMEOUT(lpass + LPASS_LPI_TCM_BLOCK_SREGR(n),
				 10 * 1000, 10, &ret, sregr_idle);
		if (ret)
			EMSG("LPI TCM bank %u did not power down", n);
	}

	res = qcom_lucidevo_pll_enable(lpass + LPASS_QDSP6SS_PLL,
				       &lpass_q6_pll_cfg);
	if (res)
		return res;

	return qcom_clock_set_rate(cc + LPASS_QDSP6SS_CORE_CFG_RCGR,
				   cc + LPASS_QDSP6SS_CORE_CMD_RCGR,
				   Q6RCG_CFG_VALUE);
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

static bool lpass_all_halted(uint32_t val)
{
	return (val & TCSR_LPASS_HALT_ALL) == TCSR_LPASS_HALT_ALL;
}

static bool lpicx_accepted(uint32_t val)
{
	return !(val & LPICX_QACCEPTN);
}

/* Isolate the LPICX NoC; retry a denied request up to nine times */
static void lpass_lpicx_isolate(vaddr_t tcsr)
{
	int ret = 0;

	io_write32(tcsr + TCSR_LPASS_LPICX_QREQN, 0);
	REG_POLL_TIMEOUT(tcsr + TCSR_LPASS_LPICX_QACCEPTN, 500, 5, &ret,
			 lpicx_accepted);
	if (!ret)
		return;

	if (io_read32(tcsr + TCSR_LPASS_LPICX_QACCEPTN) & LPICX_QDENY) {
		for (int i = 0; i < 9 && ret; i++) {
			io_write32(tcsr + TCSR_LPASS_LPICX_QREQN,
				   LPICX_QREQN_RUN);
			udelay(10);
			io_write32(tcsr + TCSR_LPASS_LPICX_QREQN, 0);
			REG_POLL_TIMEOUT(tcsr + TCSR_LPASS_LPICX_QACCEPTN, 500,
					 5, &ret, lpicx_accepted);
		}
	}
	if (ret)
		EMSG("LPICX NoC isolation not accepted");
}

/*
 * Halt the Q6 and the other LPASS bus masters and isolate the LPICX NoC,
 * then put the ADSP back in reset through the AOSS LPASS restart, with the
 * audio PDC and the LPASS host link in sync reset and the Q6 alternate
 * reset included. A step that fails is reported and the restart runs
 * anyway.
 */
static TEE_Result lpass_reset(void)
{
	vaddr_t tcsr = QCOM_IO_VA(TCSR_MUTEX_BASE, TCSR_MUTEX_SIZE);
	vaddr_t pdc = QCOM_IO_VA(RPMH_PDC_AUDIO_BASE, RPMH_PDC_AUDIO_SIZE);
	vaddr_t link = QCOM_IO_VA(LPASS_HOST_LINK_BASE, LPASS_HOST_LINK_SIZE);
	vaddr_t aoss = QCOM_IO_VA(AOSS_CC_RESTART_BASE, AOSS_CC_RESTART_SIZE);
	int ret = 0;

	if (!tcsr || !pdc || !link || !aoss)
		return TEE_ERROR_GENERIC;

	io_write32(tcsr + TCSR_LPASS_HALTREQ, TCSR_LPASS_HALT_Q6);
	REG_POLL_TIMEOUT(tcsr + TCSR_LPASS_HALTACK, Q6_HALT_ACK_TIMEOUT_US, 5,
			 &ret, bit0_set);
	if (ret)
		EMSG("ADSP bus master halt not acknowledged");
	io_write32(tcsr + TCSR_LPASS_HALTREQ, TCSR_LPASS_HALT_ALL);
	REG_POLL_TIMEOUT(tcsr + TCSR_LPASS_HALTACK, 1200, 5, &ret,
			 lpass_all_halted);
	if (ret)
		EMSG("LPASS bus master halts not acknowledged");
	lpass_lpicx_isolate(tcsr);

	io_write32(tcsr + TCSR_LPASS_SSR_Q6_ALT_ARES_EN, 1);
	io_setbits32(link, LPASS_SYNC_REQ_CHL_RSIDE);
	io_setbits32(pdc, BIT(0));
	mdelay(10);
	io_write32(aoss + AOSS_CC_LPASS_RESTART, 1);
	udelay(200);
	io_setbits32(link, LPASS_SYNC_RSP_CHL_WSIDE);
	udelay(10);
	io_clrbits32(link, LPASS_SYNC_RSP_CHL_WSIDE);
	io_clrbits32(pdc, BIT(0));

	io_write32(tcsr + TCSR_LPASS_HALTREQ, 0);
	io_write32(tcsr + TCSR_LPASS_LPICX_QREQN, LPICX_QREQN_RUN);
	io_write32(tcsr + TCSR_LPASS_SSR_Q6_ALT_ARES_EN, 0);
	io_write32(aoss + AOSS_CC_LPASS_RESTART, 0);
	udelay(200);
	io_clrbits32(link, LPASS_SYNC_REQ_CHL_RSIDE);
	udelay(100);

	return TEE_SUCCESS;
}

TEE_Result qcom_clock_pas_reset(enum qcom_clk_group group)
{
	TEE_Result res = TEE_SUCCESS;

	if (group >= QCOM_CLKS_MAX)
		return TEE_ERROR_BAD_PARAMETERS;

	if (group == QCOM_CLKS_LPASS)
		res = lpass_reset();
	else if (group == QCOM_CLKS_TURING)
		res = turing_reset();

	setup_done[group] = false;

	return res;
}
