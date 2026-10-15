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
 * Secure mappings: part of the LPASS control registers (the EFUSE EVB
 * select, the Q6 alternate reset) only takes secure accesses, which a
 * non-secure mapping drops without an error.
 */
register_phys_mem(MEM_AREA_IO_SEC, GCC_BASE, GCC_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, LPASS_BASE, LPASS_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TURING_BASE, TURING_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, QFPROM_CORR_BASE, QFPROM_CORR_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TCSR_TURING_BASE, TCSR_TURING_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_GLOBAL_RST_BASE,
		  RPMH_PDC_GLOBAL_RST_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, AOSS_CC_RST_BASE, AOSS_CC_RST_SIZE);

static bool setup_done[QCOM_CLKS_MAX];

static const struct qcom_pll_offsets lucid_evo_pll_offsets =
	QCOM_LUCID_EVO_PLL_OFFSETS;

/* Lucid OLE: the calibration L goes to the process and ring oscillator */
static const struct qcom_pll_config q6_pll_cfg = {
	.offsets = &lucid_evo_pll_offsets,
	.l_val = Q6_PLL_L_VAL,
	.cal_l_val = SHIFT_U32(Q6_PLL_CAL_L_VAL, 8) | Q6_PLL_CAL_L_VAL,
	.pre_div = 1,
	.config_ctl = Q6_PLL_CONFIG_CTL,
	.config_ctl_u = Q6_PLL_CONFIG_CTL_U,
	.config_ctl_u1 = Q6_PLL_CONFIG_CTL_U1,
	.user_ctl = Q6_PLL_USER_CTL,
	.user_ctl_u = Q6_PLL_USER_CTL_U,
};

static TEE_Result q6_pll_enable(vaddr_t pll)
{
	io_write32(pll + PLL_TEST_CTL, Q6_PLL_TEST_CTL);
	io_write32(pll + PLL_TEST_CTL_U, Q6_PLL_TEST_CTL_U);
	io_write32(pll + PLL_TEST_CTL_U1, Q6_PLL_TEST_CTL_U1);
	io_write32(pll + PLL_TEST_CTL_U2, Q6_PLL_TEST_CTL_U2);

	return qcom_lucidevo_pll_enable(pll, &q6_pll_cfg);
}

static bool gdscr_powered(uint32_t val)
{
	return val & GDSCR_PWR_ON;
}

static TEE_Result gdsc_power_on(vaddr_t gdscr)
{
	int ret = 0;

	io_clrbits32(gdscr, GDSCR_SW_COLLAPSE);
	REG_POLL_TIMEOUT(gdscr, 10 * 1000, 5, &ret, gdscr_powered);
	if (ret)
		return TEE_ERROR_TIMEOUT;

	return TEE_SUCCESS;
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
	vaddr_t cc = 0;
	TEE_Result res = TEE_SUCCESS;

	if (!gcc || !lpass)
		return TEE_ERROR_GENERIC;
	cc = lpass + LPASS_QDSP6SS_CC;

	res = qcom_clock_enable_cbc(gcc + GCC_CFG_NOC_LPASS_CBCR);
	if (res)
		return res;

	lpass_bus_on(gcc);

	/* The LPI NoC clock is either RCG-gated or needs its branch on. */
	if (io_read32(lpass + LPASS_LPI_NOC_SBM_FLAGOUTSTATUS0_LOW) &
	    LPASS_LPI_NOC_SBM_PORT2) {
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

	/*
	 * Keep the LPASS AON NoC clock running when the LPI NoC votes drop
	 * at sleep entry, so that the NoC can still accept its CX fence.
	 */
	io_setbits32(gcc + GCC_LPASS_AON_NOC_DDRSS_SHUB_CBCR,
		     CBCR_IGNORE_RPMH_CLK_DIS);

	io_setbits32(cc + LPASS_QDSP6SS_CORE_CBCR, CBCR_BRANCH_ENABLE_BIT);
	io_write32(lpass + LPASS_QDSP6SS + QDSP6SS_DBG_CFG, 0);
	io_write32(lpass + LPASS_RSC_WAIT_EVENT_OVRD_MASK,
		   LPASS_RSC_WAIT_EVENT_OVRD);

	res = qcom_clock_enable_cbc(lpass + LPASS_LPI_TCM_AXIS_HS_CBCR);
	if (res)
		return res;

	for (unsigned int n = 0; n < LPASS_LPI_TCM_BLOCKS; n++)
		io_setbits32(lpass + LPASS_LPI_TCM_BLOCK_CBCR(n),
			     LPASS_LPI_TCM_FORCE_MEM_CORE_ON |
			     CBCR_BRANCH_ENABLE_BIT);

	/* The ADSP QDSP6 runs from its Q6 PLL from the first instruction */
	res = q6_pll_enable(lpass + LPASS_QDSP6SS_PLL);
	if (res)
		return res;

	return qcom_clock_set_rate(cc + LPASS_QDSP6SS_CORE_CFG_RCGR,
				   cc + LPASS_QDSP6SS_CORE_CMD_RCGR,
				   Q6RCG_CFG_VALUE);
}

/*
 * Adaptive clock distribution of the NSP QDSP6, when fused in: protect the
 * core's first instructions with the nominal voltage code of the fuses.
 */
static TEE_Result turing_acd_init(vaddr_t acd)
{
	vaddr_t qfprom = QCOM_IO_VA(QFPROM_CORR_BASE, QFPROM_CORR_SIZE);
	uint32_t enable = 0;
	uint32_t dvm = 0;

	if (!qfprom)
		return TEE_ERROR_GENERIC;

	enable = (io_read32(qfprom + QFPROM_CALIB_ROW4_MSB) &
		  Q6_ACD_DVM_ENABLE_MASK) >> 13;
	if (!enable)
		return TEE_SUCCESS;

	io_write32(acd + QDSP6_ACDTD, 1);
	io_write32(acd + QDSP6_ACDCR, ACDCR_VALUE);
	io_write32(acd + QDSP6_ACDSSCR, ACDSSCR_VALUE);
	io_write32(acd + QDSP6_ACD_EXTINT_CFG, ACD_EXTINT_CFG_VALUE);
	io_write32(acd + QDSP6_ACD_PSC_CFG, ACD_PSC_CFG_VALUE);
	io_write32(acd + QDSP6_ACDCALIBDLY, ACDCALIBDLY_VALUE);
	io_write32(acd + QDSP6_ACDCONFIG, ACDCONFIG_VALUE);
	io_write32(acd + QDSP6_ACD_GFMUX_CFG, 1);

	if (enable & Q6_ACD_DVM_ENABLE_NOM) {
		dvm = (io_read32(qfprom + QFPROM_CALIB_ROW3_LSB) &
		       Q6_ACD_DVM_VAL3_18_0_MASK) >> 13;
		dvm |= SHIFT_U32(io_read32(qfprom + QFPROM_CALIB_ROW3_MSB) &
				 Q6_ACD_DVM_VAL3_23_19_MASK, 19);
	}

	io_write32(acd + QDSP6_ACDDVMRC, dvm & ~ACDDVMRC_TRIGGER);
	udelay(1);
	io_write32(acd + QDSP6_ACDDVMRC, dvm | ACDDVMRC_TRIGGER);
	udelay(10);
	io_write32(acd + QDSP6_ACDDVMRC, dvm & ~ACDDVMRC_TRIGGER);
	udelay(1);

	return TEE_SUCCESS;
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

	io_setbits32(turing + TURING_Q6SS_Q6_AXIM_CBCR, CBCR_HW_CTL_ENABLE_BIT);
	io_setbits32(turing + TURING_CENG_CBCR, CBCR_HW_CTL_ENABLE_BIT);
	io_setbits32(turing + TURING_NSPNOC_CBCR, CBCR_HW_CTL_ENABLE_BIT);

	/* Let the QDSP6 reset go through the alternate reset path */
	res = qcom_clock_enable_cbc(turing + TURING_Q6SS_ALT_RESET_AON_CBCR);
	if (res)
		return res;
	io_clrbits32(turing + TURING_Q6SS_ALT_RESET_CTL, ALT_ARES_BYPASS);
	io_clrbits32(turing + TURING_Q6SS_ALT_RESET_AON_CBCR,
		     CBCR_BRANCH_ENABLE_BIT);

	res = qcom_clock_enable_cbc(turing + TURING_Q6SS_AHBS_AON_CBCR);
	if (res)
		return res;

	/* Cycle the VAPSS domain once to reset its retention flops */
	res = gdsc_power_on(turing + TURING_VAPSS_GDSCR);
	if (res) {
		EMSG("VAPSS did not power up");
		return res;
	}
	io_setbits32(turing + TURING_VAPSS_GDSCR, GDSCR_RETAIN_FF_ENABLE);
	io_setbits32(turing + TURING_VAPSS_GDSCR, GDSCR_SW_COLLAPSE);

	io_write32(turing + TURING_QDSP6SS + QDSP6SS_DBG_CFG, 0);
	io_setbits32(turing + TURING_QDSP6SS_CC + TURING_QDSP6SS_CORE_CBCR,
		     CBCR_BRANCH_ENABLE_BIT);

	res = turing_acd_init(turing + TURING_QDSP6SS_ACD);
	if (res)
		return res;
	dsb();

	return TEE_SUCCESS;
}

/*
 * The NSP Q6 PLL is reachable only once the boot FSM is done, and the core
 * starts only after it is locked so that the firmware never reprograms a
 * PLL being set up here.
 */
static TEE_Result turing_start(void)
{
	vaddr_t turing = QCOM_IO_VA(TURING_BASE, TURING_SIZE);
	vaddr_t cc = turing + TURING_QDSP6SS_CC;
	TEE_Result res = TEE_SUCCESS;

	if (!turing)
		return TEE_ERROR_GENERIC;

	res = q6_pll_enable(turing + TURING_QDSP6SS_PLL);
	if (res)
		return res;

	res = qcom_clock_set_rate(cc + TURING_QDSP6SS_CORE_CFG_RCGR,
				  cc + TURING_QDSP6SS_CORE_CMD_RCGR,
				  Q6RCG_CFG_VALUE | Q6RCG_HW_CLK_CONTROL);
	if (res)
		return res;
	udelay(5);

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

/*
 * Put the CDSP through a full subsystem restart: QDSP6 full reset through
 * the alternate reset path, retention logic reset, config NoC traffic cut,
 * mem NoC traffic halted if the DSP is powered and busy, then the PDC sync
 * reset around the AOSS compute subsystem restart.
 */
static TEE_Result turing_reset(void)
{
	vaddr_t gcc = QCOM_IO_VA(GCC_BASE, GCC_SIZE);
	vaddr_t turing = QCOM_IO_VA(TURING_BASE, TURING_SIZE);
	vaddr_t tcsr = QCOM_IO_VA(TCSR_TURING_BASE, TCSR_TURING_SIZE);
	vaddr_t pdc = QCOM_IO_VA(RPMH_PDC_GLOBAL_RST_BASE,
				 RPMH_PDC_GLOBAL_RST_SIZE);
	vaddr_t aoss = QCOM_IO_VA(AOSS_CC_RST_BASE, AOSS_CC_RST_SIZE);

	if (!gcc || !turing || !tcsr || !pdc || !aoss)
		return TEE_ERROR_GENERIC;

	/* Failures are reported; the restart below still resets the CDSP */
	if (qcom_clock_enable_cbc(turing + TURING_Q6SS_ALT_RESET_AON_CBCR))
		EMSG("CDSP alternate reset clock did not start");
	io_setbits32(turing + TURING_Q6SS_ALT_RESET_CTL, ALT_ARES_BYPASS);

	io_setbits32(turing + TURING_QDSP6SS + QDSP6SS_RET_CFG,
		     QDSP6SS_RET_CFG_RET_ARES_ENA);

	io_clrbits32(gcc + GCC_TURING_CFG_AHB_CBCR, CBCR_BRANCH_ENABLE_BIT);

	/* Either master port busy means traffic may still be in flight */
	if ((io_read32(tcsr + TCSR_TURING_PWR_ON) & BIT(0)) &&
	    (!(io_read32(tcsr + TCSR_TURING_MASTER_IDLE) & BIT(0)) ||
	     !(io_read32(tcsr + TCSR_TURING_IL1_MASTER_IDLE) & BIT(0))) &&
	    qcom_q6_halt(tcsr + TCSR_TURING_HALTREQ,
			 tcsr + TCSR_TURING_HALTACK))
		EMSG("CDSP halt not acknowledged");

	if (qcom_clock_enable_cbc(gcc + GCC_TURING_CFG_AHB_CBCR))
		EMSG("CDSP config bus clock did not start");

	io_setbits32(pdc + RPMH_PDC_SYNC_RESET, PDC_SYNC_RESET_COMPUTE);
	io_write32(aoss + AOSS_CC_COMPUTESS_RESTART, 1);
	udelay(200);
	io_clrbits32(tcsr + TCSR_TURING_HALTREQ, Q6_HALT_BIT);
	mdelay(10);
	io_clrbits32(pdc + RPMH_PDC_SYNC_RESET, PDC_SYNC_RESET_COMPUTE);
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

	if (!res)
		setup_done[group] = false;

	return res;
}
