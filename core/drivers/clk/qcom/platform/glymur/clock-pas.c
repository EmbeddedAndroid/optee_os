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
#include <stdbool.h>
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
register_phys_mem(MEM_AREA_IO_SEC, TCSR_LPASS_BASE, TCSR_LPASS_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TCSR_TURING_BASE, TCSR_TURING_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TCSR_SOC_HW_VERSION_BASE,
		  TCSR_SOC_HW_VERSION_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TCSR_LPASS_QCHANNEL_BASE,
		  TCSR_LPASS_QCHANNEL_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_AUDIO_RST_BASE,
		  RPMH_PDC_AUDIO_RST_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_COMPUTE_RST_BASE,
		  RPMH_PDC_COMPUTE_RST_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_COMPUTE_SEQ_BASE,
		  RPMH_PDC_COMPUTE_SEQ_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, LPASS_HOST_LINK_BASE, LPASS_HOST_LINK_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, SPEL_SYS_BASE, SPEL_SYS_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, AOSS_CC_RST_BASE, AOSS_CC_RST_SIZE);

static bool setup_done[QCOM_CLKS_MAX];
static bool lpass_started;

static const struct qcom_pll_offsets lucid_evo_pll_offsets =
	QCOM_LUCID_EVO_PLL_OFFSETS;

/*
 * Taycan Q6 PLLs share the Lucid EVO register layout. The calibration L
 * goes to the process and ring oscillator fields; the test controls are
 * all zero. Version 1 silicon takes a different CONFIG_CTL_U.
 */
static TEE_Result q6_pll_enable(vaddr_t pll, uint32_t l_val)
{
	vaddr_t tcsr = QCOM_IO_VA(TCSR_SOC_HW_VERSION_BASE,
				  TCSR_SOC_HW_VERSION_SIZE);
	struct qcom_pll_config cfg = {
		.offsets = &lucid_evo_pll_offsets,
		.l_val = l_val,
		.cal_l_val = SHIFT_U32(Q6_PLL_CAL_L_VAL, 8) | Q6_PLL_CAL_L_VAL,
		.pre_div = 1,
		.config_ctl = Q6_PLL_CONFIG_CTL,
		.config_ctl_u = Q6_PLL_CONFIG_CTL_U,
		.config_ctl_u1 = Q6_PLL_CONFIG_CTL_U1,
		.user_ctl = Q6_PLL_USER_CTL,
		.user_ctl_u = Q6_PLL_USER_CTL_U,
	};
	uint32_t major = 0;

	if (!tcsr)
		return TEE_ERROR_GENERIC;

	major = (io_read32(tcsr + TCSR_SOC_HW_VERSION) &
		 SOC_HW_VERSION_MAJOR) >> 8;
	if (major < 2)
		cfg.config_ctl_u = Q6_PLL_CONFIG_CTL_U_V1;

	io_write32(pll + PLL_TEST_CTL, 0);
	io_write32(pll + PLL_TEST_CTL_U, 0);
	io_write32(pll + PLL_TEST_CTL_U1, 0);
	io_write32(pll + PLL_TEST_CTL_U2, 0);

	return qcom_lucidevo_pll_enable(pll, &cfg);
}

/*
 * The LPASS path to DDR the Q6 fetches its image over: the LPASS QTB (its
 * SMMU translation buffer) power domain and clocks and the HSCNOC SHUB
 * clocks, which OP-TEE votes for and enables itself before the ADSP starts.
 * The LPASS core HM GDSC is left to the ADSP: it collapses that domain
 * itself while booting, and a software power-on would keep the collapse from
 * completing.
 */
static void lpass_bus_on(vaddr_t gcc)
{
	static const uint32_t gcc_cbcr[] = {
		GCC_HSCNOC_LPASS_AUDIO_QTB_CBCR, GCC_LPASS_QTB_AHB_CBCR,
		GCC_QMIP_LPASS_QTB_AHB_CBCR, GCC_HSCNOC_LPASS_SHUB_CBCR,
		GCC_LPASS_AON_NOC_HSCNOC_SHUB_CBCR,
		GCC_LPASS_AGGRE_NOC_HSCNOC_SHUB_CBCR,
		GCC_LPASS_AGGRE_NOC_MPU_CLIENT_HSCNOC_SHUB_CBCR,
		GCC_LPASS_HW_AF_NOC_HSCNOC_SHUB_CBCR,
	};

	/*
	 * The QTB power domain is under hardware control and its clock and
	 * power are voteable: vote for both; the domain comes up on demand.
	 */
	io_setbits32(gcc + GCC_HYP_VOTE_LPASS_QTB_CLK, CBCR_BRANCH_ENABLE_BIT);
	io_clrbits32(gcc + GCC_HYP_VOTE_LPASS_QTB_GDS, GDSCR_SW_COLLAPSE);

	/*
	 * Enable only: the SHUB clocks run when the LPASS interconnect vote
	 * brings up the memory NoC, so they need not be on yet.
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

	/*
	 * The LPI NoC clock branch is needed only while the NoC's own RCG
	 * enable is not asserted.
	 */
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
	res = q6_pll_enable(lpass + LPASS_QDSP6SS_PLL, LPASS_Q6_PLL_L_VAL);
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

	io_setbits32(turing + TURING_NSPAUX_GDSCR, GDSCR_HW_CONTROL);

	res = qcom_clock_enable_cbc(gcc + GCC_TURING_CFG_AHB_CBCR);
	if (res)
		return res;

	/*
	 * The NSP NoC clock is software enabled: its hardware clock control
	 * can glitch the NoC clock on request.
	 */
	io_setbits32(turing + TURING_NSPNOC_CBCR, CBCR_BRANCH_ENABLE_BIT);

	res = qcom_clock_enable_cbc(turing + TURING_Q6SS_AHBS_AON_CBCR);
	if (res)
		return res;

	io_write32(turing + TURING_QDSP6SS + QDSP6SS_DBG_CFG, 0);
	io_setbits32(turing + TURING_QDSP6SS_CC + TURING_QDSP6SS_CORE_CBCR,
		     CBCR_BRANCH_ENABLE_BIT);
	dsb();

	return TEE_SUCCESS;
}

/*
 * The NSP Q6 PLL is set up while the boot FSM holds at its break point,
 * before the core is released.
 */
static TEE_Result turing_start(void)
{
	vaddr_t turing = QCOM_IO_VA(TURING_BASE, TURING_SIZE);
	vaddr_t cc = turing + TURING_QDSP6SS_CC;
	TEE_Result res = TEE_SUCCESS;

	if (!turing)
		return TEE_ERROR_GENERIC;

	res = q6_pll_enable(turing + TURING_QDSP6SS_PLL, TURING_Q6_PLL_L_VAL);
	if (res)
		return res;

	return qcom_clock_set_rate(cc + TURING_QDSP6SS_CORE_CFG_RCGR,
				   cc + TURING_QDSP6SS_CORE_CMD_RCGR,
				   Q6RCG_CFG_VALUE);
}

static TEE_Result lpass_audio_hm_reset(vaddr_t lpass);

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
		/*
		 * The first start finds LPASS_AUDIO_HM as the boot firmware
		 * left it, and the ADSP's WSA SoundWire transfers then fail;
		 * later starts follow lpass_reset().
		 */
		if (!lpass_started) {
			vaddr_t lpass = QCOM_IO_VA(LPASS_BASE, LPASS_SIZE);

			if (!lpass) {
				res = TEE_ERROR_GENERIC;
				break;
			}
			res = lpass_audio_hm_reset(lpass);
			if (res)
				break;
			io_write32(lpass + LPASS_QDSP6SS + QDSP6SS_RET_CFG,
				   QDSP6SS_RET_CFG_RET_ARES_ENA |
				   QDSP6SS_RET_CFG_NRET_ARES_ENA);
			io_setbits32(lpass + LPASS_ALT_RESET_Q6SS, BIT(0));
			lpass_started = true;
		}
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

#define NSP_PWR_FSM_TIMEOUT_US			100

static bool turing_idle(vaddr_t tcsr)
{
	return (io_read32(tcsr + TCSR_TURING_MASTER_IDLE) & BIT(0)) &&
	       (io_read32(tcsr + TCSR_TURING_IL1_MASTER_IDLE) & BIT(0));
}

/*
 * Park the NSP power FSM so that the PDC does not sequence it meanwhile.
 * The override is left set: the CDSP boots and restarts with it.
 */
static void turing_park_pwr_fsm(void)
{
	vaddr_t spel = QCOM_IO_VA(SPEL_SYS_BASE, SPEL_SYS_SIZE);
	vaddr_t seq = QCOM_IO_VA(RPMH_PDC_COMPUTE_SEQ_BASE,
				 RPMH_PDC_COMPUTE_SEQ_SIZE);
	uint64_t timeout = 0;

	if (!spel || !seq || !io_read32(spel + SPEL_SYS_NSP_PWR_FSM_STATUS))
		return;

	io_write32(seq + RPMH_PDC_COMPUTE_SEQ_PWR_CTRL_OVERRIDE_MASK,
		   NSP_PWR_CTRL_OVERRIDE);
	io_write32(seq + RPMH_PDC_COMPUTE_SEQ_PWR_CTRL_OVERRIDE_VAL,
		   NSP_PWR_CTRL_OVERRIDE);

	timeout = timeout_init_us(NSP_PWR_FSM_TIMEOUT_US);
	while (io_read32(spel + SPEL_SYS_NSP_PWR_FSM_STATUS) !=
	       NSP_PWR_FSM_PARKED) {
		if (timeout_elapsed(timeout)) {
			EMSG("NSP power FSM not parked");
			return;
		}
		udelay(1);
	}
}

/*
 * Put the CDSP through a full subsystem restart: QDSP6 full reset through
 * the alternate reset path, retention logic reset, config NoC traffic cut,
 * mem NoC traffic halted if the DSP is powered, then the compute PDC sync
 * reset around the AOSS compute subsystem restart.
 */
static TEE_Result turing_reset(void)
{
	vaddr_t gcc = QCOM_IO_VA(GCC_BASE, GCC_SIZE);
	vaddr_t turing = QCOM_IO_VA(TURING_BASE, TURING_SIZE);
	vaddr_t tcsr = QCOM_IO_VA(TCSR_TURING_BASE, TCSR_TURING_SIZE);
	vaddr_t pdc = QCOM_IO_VA(RPMH_PDC_COMPUTE_RST_BASE,
				 RPMH_PDC_COMPUTE_RST_SIZE);
	vaddr_t aoss = QCOM_IO_VA(AOSS_CC_RST_BASE, AOSS_CC_RST_SIZE);
	uint64_t timeout = 0;
	bool cfg_on = false;

	if (!gcc || !turing || !tcsr || !pdc || !aoss)
		return TEE_ERROR_GENERIC;

	turing_park_pwr_fsm();

	/* Failures are reported; the restart below still resets the CDSP */
	if (qcom_clock_enable_cbc(turing + TURING_Q6SS_ALT_RESET_AON_CBCR))
		EMSG("CDSP alternate reset clock did not start");
	io_setbits32(turing + TURING_Q6SS_ALT_RESET_CTL, ALT_ARES_BYPASS);

	io_write32(turing + TURING_QDSP6SS + QDSP6SS_RET_CFG,
		   QDSP6SS_RET_CFG_RET_ARES_ENA |
		   QDSP6SS_RET_CFG_NRET_ARES_ENA);

	io_clrbits32(gcc + GCC_TURING_CFG_AHB_CBCR, CBCR_BRANCH_ENABLE_BIT);

	if ((io_read32(tcsr + TCSR_TURING_PWR_ON) & BIT(0)) &&
	    qcom_q6_halt(tcsr + TCSR_TURING_HALTREQ,
			 tcsr + TCSR_TURING_HALTACK))
		EMSG("CDSP halt not acknowledged");

	cfg_on = !qcom_clock_enable_cbc(gcc + GCC_TURING_CFG_AHB_CBCR);
	if (!cfg_on)
		EMSG("CDSP config bus clock did not start");

	io_setbits32(pdc + RPMH_PDC_COMPUTE_SYNC_RESET, BIT(0));
	io_write32(aoss + AOSS_CC_COMPUTESS_RESTART, 1);
	udelay(200);
	io_clrbits32(tcsr + TCSR_TURING_HALTREQ, Q6_HALT_BIT);
	mdelay(10);
	io_clrbits32(pdc + RPMH_PDC_COMPUTE_SYNC_RESET, BIT(0));
	io_write32(aoss + AOSS_CC_COMPUTESS_RESTART, 0);
	dsb();

	timeout = timeout_init_us(Q6_HALT_ACK_TIMEOUT_US);
	while (!turing_idle(tcsr)) {
		if (timeout_elapsed(timeout)) {
			EMSG("CDSP masters not idle after restart");
			break;
		}
		udelay(5);
	}

	/* The registers below sit behind the Turing config bus clock */
	if (!cfg_on)
		return TEE_SUCCESS;

	io_clrbits32(turing + TURING_Q6SS_ALT_RESET_CTL, ALT_ARES_BYPASS);
	io_clrbits32(turing + TURING_Q6SS_ALT_RESET_AON_CBCR,
		     CBCR_BRANCH_ENABLE_BIT);
	udelay(200);

	return TEE_SUCCESS;
}

static bool gdscr_on(uint32_t val)
{
	return val & GDSCR_PWR_ON;
}

static bool gdscr_off(uint32_t val)
{
	return !(val & GDSCR_PWR_ON);
}

static bool bcr_reset_done(uint32_t val)
{
	return val & BCR_BLK_ARES_COMPLETE;
}

static bool pdc_hm_on(uint32_t val)
{
	return val & PDC_HM_GDS_POWER_ON_STATUS;
}

static bool island_off(uint32_t val)
{
	return !(val & LPI_HM_IN_ISLAND_MODE);
}

static bool q6_halted(uint32_t val)
{
	return val & TCSR_LPASS_HALT_Q6;
}

static bool lpass_all_halted(uint32_t val)
{
	return (val & TCSR_LPASS_HALT_ALL) == TCSR_LPASS_HALT_ALL;
}

/* Both Q-channels, LPICX and CHIPCX, accepted and neither denied */
static bool lpi_noc_halted(uint32_t val)
{
	return !val;
}

static bool lpass_in_island(vaddr_t lpass)
{
	return io_read32(lpass + LPASS_LPI_HM_ISLAND_MODE_STATUS) &
	       LPI_HM_IN_ISLAND_MODE;
}

/* Collapse LPASS_CORE_HM with its core RCG on XO and its PLL in standby */
static void lpass_core_hm_collapse(vaddr_t lpass)
{
	int ret = 0;

	if (!(io_read32(lpass + LPASS_CORE_HM_GDSCR) & GDSCR_PWR_ON))
		return;

	if (qcom_clock_set_rate(lpass + LPASS_CORE_CC_CORE_CFG_RCGR,
				lpass + LPASS_CORE_CC_CORE_CMD_RCGR,
				io_read32(lpass + LPASS_CORE_CC_CORE_CFG_RCGR) &
				~(RCGR_SRC_SEL_MASK | RCGR_SRC_DIV_MASK)))
		EMSG("LPASS core RCG did not switch to XO");
	io_clrbits32(lpass + LPASS_CORE_CC_DIG_PLL_OPMODE, PLL_OPMODE_MASK);

	io_setbits32(lpass + LPASS_AON_CC_CORE_HM_COLLAPSE_VOTE, BIT(0));
	io_setbits32(lpass + LPASS_CORE_HM_GDSCR, GDSCR_SW_COLLAPSE);
	REG_POLL_TIMEOUT(lpass + LPASS_CORE_HM_GDSCR, 10 * 1000, 5, &ret,
			 gdscr_off);
	if (ret)
		EMSG("LPASS_CORE_HM did not collapse");
}

/*
 * Reset LPASS_AUDIO_HM through its BCR, which leaves the LPASS MPUs alone,
 * stop its PLLs and collapse it
 */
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
	REG_POLL_TIMEOUT(lpass + LPASS_AON_CC_AUDIO_HM_GDSCR, 10 * 1000, 5,
			 &ret, gdscr_off);
	if (ret)
		EMSG("LPASS_AUDIO_HM did not collapse");

	return TEE_SUCCESS;
}

/* Halt the QDSP6 and the other LPASS bus masters, then the LPI NoC */
static void lpass_halt(vaddr_t tcsr, vaddr_t qch)
{
	int ret = 0;

	/* A wedged QDSP6 may never acknowledge: go on after the timeout */
	io_write32(tcsr + TCSR_LPASS_HALTREQ, TCSR_LPASS_HALT_Q6);
	REG_POLL_TIMEOUT(tcsr + TCSR_LPASS_HALTACK, Q6_HALT_ACK_TIMEOUT_US, 5,
			 &ret, q6_halted);
	if (ret)
		EMSG("ADSP halt not acknowledged");
	io_write32(tcsr + TCSR_LPASS_HALTREQ, TCSR_LPASS_HALT_ALL);
	REG_POLL_TIMEOUT(tcsr + TCSR_LPASS_HALTACK, 500, 5, &ret,
			 lpass_all_halted);

	/* A denied Q-channel request is withdrawn and made once more */
	io_write32(qch + TCSR_LPASS_LPICX_QREQN, 0);
	REG_POLL_TIMEOUT(qch + TCSR_LPASS_LPICX_QACCEPTN, 500, 5, &ret,
			 lpi_noc_halted);
	if (ret && (io_read32(qch + TCSR_LPASS_LPICX_QACCEPTN) & LPICX_QDENY)) {
		io_write32(qch + TCSR_LPASS_LPICX_QREQN, LPICX_QREQN_RUN);
		udelay(10);
		io_write32(qch + TCSR_LPASS_LPICX_QREQN, 0);
		REG_POLL_TIMEOUT(qch + TCSR_LPASS_LPICX_QACCEPTN, 500, 5,
				 &ret, lpi_noc_halted);
	}
}

/*
 * Put the ADSP through a full LPASS subsystem restart: collapse the LPASS
 * core and audio hardware modules (the audio one is left alone while an
 * LPI island is active), halt the QDSP6, the other LPASS bus masters and
 * the LPI NoC, then run the AOSS LPASS restart with the LPASS host link
 * and the audio PDC in sync reset.
 */
static TEE_Result lpass_reset(void)
{
	vaddr_t lpass = QCOM_IO_VA(LPASS_BASE, LPASS_SIZE);
	vaddr_t tcsr = QCOM_IO_VA(TCSR_LPASS_BASE, TCSR_LPASS_SIZE);
	vaddr_t qch = QCOM_IO_VA(TCSR_LPASS_QCHANNEL_BASE,
				 TCSR_LPASS_QCHANNEL_SIZE);
	vaddr_t pdc = QCOM_IO_VA(RPMH_PDC_AUDIO_RST_BASE,
				 RPMH_PDC_AUDIO_RST_SIZE);
	vaddr_t link = QCOM_IO_VA(LPASS_HOST_LINK_BASE, LPASS_HOST_LINK_SIZE);
	vaddr_t aoss = QCOM_IO_VA(AOSS_CC_RST_BASE, AOSS_CC_RST_SIZE);
	TEE_Result res = TEE_SUCCESS;
	int ret = 0;

	if (!lpass || !tcsr || !qch || !pdc || !link || !aoss)
		return TEE_ERROR_GENERIC;

	/* A pending debug vote would keep the core out of the reset */
	io_write32(lpass + LPASS_CORE_GDSCR_DEBUG_VOTE, 0);
	io_clrbits32(lpass + LPASS_CORE_HM_GDSCR, GDSCR_RETAIN_FF_ENABLE);
	lpass_core_hm_collapse(lpass);

	if (lpass_in_island(lpass)) {
		io_setbits32(lpass + LPASS_PDC_HM_GDS_OVERRIDE_CTRL,
			     PDC_HM_GDS_SW_OVERRIDE);
		REG_POLL_TIMEOUT(lpass + LPASS_PDC_HM_GDS_OVERRIDE_CTRL, 500, 1,
				 &ret, pdc_hm_on);
		REG_POLL_TIMEOUT(lpass + LPASS_LPI_HM_ISLAND_MODE_STATUS, 500,
				 1, &ret, island_off);
	}

	/*
	 * A failure from here on is reported, but the DSP is still halted
	 * and the subsystem restarted: it is stopped either way.
	 */
	if (lpass_in_island(lpass)) {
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

	lpass_halt(tcsr, qch);

	io_setbits32(link, LPASS_SYNC_REQ_CHL_RSIDE);
	io_setbits32(pdc + RPMH_PDC_AUDIO_SYNC_RESET, BIT(0));
	mdelay(10);
	io_setbits32(aoss + AOSS_CC_LPASS_RESTART, BIT(0));
	udelay(200);
	io_setbits32(link, LPASS_SYNC_RSP_CHL_WSIDE);
	udelay(1);
	io_clrbits32(link, LPASS_SYNC_RSP_CHL_WSIDE);
	io_clrbits32(pdc + RPMH_PDC_AUDIO_SYNC_RESET, BIT(0));

	io_write32(tcsr + TCSR_LPASS_HALTREQ, 0);
	io_write32(qch + TCSR_LPASS_LPICX_QREQN, LPICX_QREQN_RUN);
	io_clrbits32(aoss + AOSS_CC_LPASS_RESTART, BIT(0));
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

	if (!res)
		setup_done[group] = false;

	return res;
}
