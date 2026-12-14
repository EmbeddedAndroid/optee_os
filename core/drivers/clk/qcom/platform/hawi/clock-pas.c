// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/clk.h>
#include <drivers/clk_qcom.h>
#include <io.h>
#include <kernel/delay.h>
#include <mm/core_memprot.h>
#include <mm/core_mmu.h>
#include <platform_config.h>
#include <stdint.h>
#include <trace.h>
#include <util.h>

#include "clock_group.h"

/*
 * clk.c registers GCC_BASE MEM_AREA_IO_NSEC; map it secure like the LPASS
 * and Turing windows, phys_to_virt_io() prefers MEM_AREA_IO_SEC entries.
 */
register_phys_mem(MEM_AREA_IO_SEC, GCC_BASE, GCC_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, LPASS_BASE, LPASS_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TURING_BASE, TURING_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TCSR_TURING_BASE, TCSR_TURING_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TCSR_LPASS_BASE, TCSR_LPASS_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TCSR_LPICX_BASE, TCSR_LPICX_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_AUDIO_BASE, RPMH_PDC_AUDIO_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_COMPUTE_BASE,
		  RPMH_PDC_COMPUTE_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, AOSS_CC_RESTART_BASE, AOSS_CC_RESTART_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, SPEL_CONFIG_BASE, SPEL_CONFIG_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_COMPUTE_SEQ_BASE,
		  RPMH_PDC_COMPUTE_SEQ_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, LPASS_HOST_LINK_BASE, LPASS_HOST_LINK_SIZE);

/* Taycan EHA-T PLL registers, relative to the PLL */
#define PLL_MODE			0x0
#define PLL_OPMODE			0x4
#define PLL_L_VAL			0x10
#define PLL_ALPHA_VAL			0x14
#define PLL_USER_CTL			0x18
#define PLL_USER_CTL_U			0x1c
#define PLL_CONFIG_CTL			0x20
#define PLL_CONFIG_CTL_U		0x24
#define PLL_CONFIG_CTL_U1		0x28

#define PLL_MODE_OUTCTRL		BIT(0)
#define PLL_MODE_RESET_N		BIT(2)
#define PLL_MODE_LOCK_DET		BIT(31)
#define PLL_OPMODE_STANDBY		0x0
#define PLL_OPMODE_RUN			0x1
#define PLL_CAL_L_SHIFT			16
#define PLL_USER_CTL_PLLOUT_MAIN_EN	BIT(0)

/* The bus master halts give up after these and the restart goes on */
#define TURING_HALT_TIMEOUT_US		1000
#define LPASS_Q6_HALT_TIMEOUT_US	500
#define LPASS_HALT_TIMEOUT_US		1200
#define LPICX_ISOLATE_TIMEOUT_US	500
#define LPICX_ISOLATE_RETRIES		9
/* At least nine sleep clock cycles for the restart to propagate */
#define TURING_RESTART_HOLD_US		300
/* SPEL parks its NSP power FSM within 5 us of the PDC override */
#define SPEL_PARK_TIMEOUT_US		5
/* At least four sleep clock cycles */
#define LPASS_RESTART_HOLD_US		200
#define LPASS_RESTART_SETTLE_US		100

static bool setup_done[QCOM_CLKS_MAX];
static unsigned int lpi_tcm_banks = LPASS_LPI_TCM_BLOCKS;
static bool nsp_halt_loopback = true;

static vaddr_t map(paddr_t pa, size_t size)
{
	struct io_pa_va io = { .pa = pa };

	return io_pa_or_va(&io, size);
}

/*
 * The LPASS path to DDR the Q6 fetches its image over: the LPASS QTB power
 * domain and clocks and the DDRSS SHUB NoC clocks.
 */
static void lpass_bus_on(vaddr_t gcc)
{
	static const uint32_t gcc_cbcr[] = {
		GCC_DDRSS_LPASS_SHUB_CBCR, GCC_QMIP_LPASS_QTB_AHB_CBCR,
		GCC_LPASS_AON_NOC_DDRSS_SHUB_CBCR,
		GCC_LPASS_LPICX_NOC_DDRSS_SHUB_CBCR,
		GCC_LPASS_AGGRE_NOC_DDRSS_SHUB_CBCR, GCC_LPASS_QTB_AHB_CBCR,
		GCC_LPASS_AUDIO_QTB_CBCR,
	};

	/* The QTB power domain comes up on demand once voted for */
	io_setbits32(gcc + GCC_HYP_VOTE_LPASS_QTB_CLK, CBCR_BRANCH_ENABLE_BIT);
	io_clrbits32(gcc + GCC_HYP_VOTE_LPASS_QTB_GDS, GDSCR_SW_COLLAPSE);

	for (size_t i = 0; i < ARRAY_SIZE(gcc_cbcr); i++)
		io_setbits32(gcc + gcc_cbcr[i], CBCR_BRANCH_ENABLE_BIT);
}

/*
 * Configuration access into LPASS and its QDSP6SS, the image path to DDR,
 * the Q6 AXI master and the LPI TCM, its banks retained across an LPASS
 * power collapse. The Q6 PLL and core clock wait for the boot FSM.
 */
static TEE_Result lpass_setup(void)
{
	vaddr_t gcc = map(GCC_BASE, GCC_SIZE);
	vaddr_t lpass = map(LPASS_BASE, LPASS_SIZE);
	TEE_Result res = TEE_SUCCESS;
	unsigned int n = 0;

	if (!gcc || !lpass)
		return TEE_ERROR_GENERIC;

	res = qcom_clock_enable_cbc(gcc + GCC_CFG_NOC_LPASS_CBCR);
	if (!res)
		res = qcom_clock_enable_cbc(gcc + GCC_LPASS_CFG_NOC_SWAY_CBCR);
	if (res)
		return res;

	lpass_bus_on(gcc);

	res = qcom_clock_enable_cbc(lpass + LPASS_AON_CC_Q6_AHBS_CBCR);
	if (res)
		return res;

	/* The LPI NoC clock is gated by the NoC or needs its branch on */
	if (io_read32(lpass + LPASS_LPI_NOC_HS_CLK_ENABLE_LOW) &
	    LPI_NOC_HS_NANO_RCG_EN) {
		io_clrbits32(lpass + LPASS_AON_CC_LPI_NOC_HS_CBCR,
			     CBCR_BRANCH_ENABLE_BIT);
	} else {
		res = qcom_clock_enable_cbc(lpass +
					    LPASS_AON_CC_LPI_NOC_HS_CBCR);
		if (res)
			return res;
	}

	/* The Q6 AXI master clock stays on after the hand-off */
	res = qcom_clock_enable_cbc(lpass + LPASS_AON_CC_Q6_AXIM_CBCR);
	if (res)
		return res;

	/* Hawi keeps the Q6 trace bus master clock on */
	io_setbits32(lpass + LPASS_AON_CC_Q6_ATBM_CBCR, CBCR_BRANCH_ENABLE_BIT);
	io_write32(lpass + LPASS_RSC_WAIT_EVENT_OVRD_MASK,
		   LPASS_RSC_WAIT_EVENT_OVRD);

	res = qcom_clock_enable_cbc(lpass + LPASS_LPI_TCM_AXIS_HS_CBCR);
	if (res)
		return res;

	for (n = 0; n < lpi_tcm_banks; n++)
		io_setbits32(lpass + LPASS_LPI_TCM_BLOCK_CBCR(n),
			     LPI_TCM_FORCE_MEM_CORE_ON |
			     CBCR_BRANCH_ENABLE_BIT);
	dsb();

	return TEE_SUCCESS;
}

static TEE_Result turing_setup(void)
{
	vaddr_t gcc = map(GCC_BASE, GCC_SIZE);
	vaddr_t turing = map(TURING_BASE, TURING_SIZE);
	TEE_Result res = TEE_SUCCESS;

	if (!gcc || !turing)
		return TEE_ERROR_GENERIC;

	res = qcom_clock_enable_cbc(gcc + GCC_TURING_CFG_AHB_CBCR);
	if (res)
		return res;

	/*
	 * NSP_AUX goes under hardware control here, at the first start. The
	 * NSP NoC proxy vote Linux casts before the start may come earlier.
	 */
	io_setbits32(turing + TURING_NSPAUX_GDSCR, GDSCR_HW_CONTROL);
	/*
	 * On the SM8975 a restart must only halt the NSP requests, not run the
	 * GDS hardware control sequence, or the NSP bus misbehaves after it.
	 */
	if (nsp_halt_loopback)
		io_setbits32(turing + TURING_IPS_HALTREQ_TO_ACK_FALLBACK_EN,
			     NSP_HALTREQ_TO_ACK_FALLBACK_EN |
			     CENG_HALTREQ_TO_ACK_LOOPBACK_EN |
			     NSP_NOC_HALTREQ_TO_ACK_LOOPBACK_EN);

	res = qcom_clock_enable_cbc(turing + TURING_Q6SS_AHBS_AON_CBCR);
	if (res)
		return res;
	dsb();

	return TEE_SUCCESS;
}

static TEE_Result taycan_eha_t_pll_enable(vaddr_t pll, uint32_t l_val)
{
	uint32_t val = 0;

	if ((io_read32(pll + PLL_MODE) & PLL_MODE_OUTCTRL) &&
	    io_read32(pll + PLL_OPMODE) == PLL_OPMODE_RUN)
		return TEE_SUCCESS;

	io_write32(pll + PLL_L_VAL, l_val |
		   SHIFT_U32(Q6_PLL_CAL_L_VAL, PLL_CAL_L_SHIFT));
	io_write32(pll + PLL_ALPHA_VAL, 0);
	io_write32(pll + PLL_CONFIG_CTL, Q6_PLL_CONFIG_CTL);
	io_write32(pll + PLL_CONFIG_CTL_U, Q6_PLL_CONFIG_CTL_U);
	io_write32(pll + PLL_CONFIG_CTL_U1, Q6_PLL_CONFIG_CTL_U1);
	io_write32(pll + PLL_USER_CTL, 0);
	io_write32(pll + PLL_USER_CTL_U, Q6_PLL_USER_CTL_U);

	io_clrbits32(pll + PLL_MODE, PLL_MODE_OUTCTRL);
	io_write32(pll + PLL_OPMODE, PLL_OPMODE_STANDBY);
	io_setbits32(pll + PLL_MODE, PLL_MODE_RESET_N);

	io_write32(pll + PLL_OPMODE, PLL_OPMODE_RUN);
	if (IO_READ32_POLL_TIMEOUT(pll + PLL_MODE, val,
				   val & PLL_MODE_LOCK_DET,
				   QCOM_CLK_POLL_DELAY_US,
				   QCOM_CLK_POLL_TIMEOUT_US)) {
		EMSG("Q6 PLL did not lock, L %#"PRIx32, l_val);
		return TEE_ERROR_TIMEOUT;
	}

	io_setbits32(pll + PLL_USER_CTL, PLL_USER_CTL_PLLOUT_MAIN_EN);
	io_setbits32(pll + PLL_MODE, PLL_MODE_OUTCTRL);

	return TEE_SUCCESS;
}

/*
 * Lock the ADSP Q6 PLL on XO, move the core RCG onto it and turn the core
 * clock on: the PAS code runs this while the boot FSM waits at its
 * auto-break, before the core runs.
 */
static TEE_Result lpass_start(void)
{
	vaddr_t lpass = map(LPASS_BASE, LPASS_SIZE);
	vaddr_t cc = lpass + LPASS_QDSP6SS_CC;
	TEE_Result res = TEE_SUCCESS;

	if (!lpass)
		return TEE_ERROR_GENERIC;

	/* XO is the reference above 864 MHz */
	io_clrbits32(lpass + LPASS_AON_CC_Q6_MISC, Q6_REF_CLK_SEL_RO_PLL);

	res = taycan_eha_t_pll_enable(lpass + LPASS_QDSP6SS_PLL,
				      LPASS_Q6_PLL_L_VAL);
	if (res)
		return res;

	res = qcom_clock_set_rate(cc + LPASS_QDSP6SS_CORE_CFG_RCGR,
				  cc + LPASS_QDSP6SS_CORE_CMD_RCGR,
				  Q6RCG_CFG_VALUE);
	if (res)
		return res;

	io_setbits32(cc + LPASS_QDSP6SS_CORE_CBCR, CBCR_BRANCH_ENABLE_BIT);
	dsb();

	return TEE_SUCCESS;
}

/*
 * Lock the NSP Q6 PLL and move the core RCG onto it: the PAS code runs this
 * while the boot FSM waits at its auto-break, before the core runs.
 */
static TEE_Result turing_start(void)
{
	vaddr_t turing = map(TURING_BASE, TURING_SIZE);
	vaddr_t cc = turing + TURING_QDSP6SS_CC;
	TEE_Result res = TEE_SUCCESS;

	if (!turing)
		return TEE_ERROR_GENERIC;

	res = taycan_eha_t_pll_enable(turing + TURING_QDSP6SS_PLL,
				      TURING_Q6_PLL_L_VAL);
	if (res)
		return res;

	return qcom_clock_set_rate(cc + TURING_QDSP6SS_CORE_CFG_RCGR,
				   cc + TURING_QDSP6SS_CORE_CMD_RCGR,
				   Q6RCG_CFG_VALUE);
}

void qcom_clock_pas_set_lpi_tcm_banks(unsigned int banks)
{
	lpi_tcm_banks = MIN(banks, (unsigned int)LPASS_LPI_TCM_BLOCKS);
}

void qcom_clock_pas_set_nsp_halt_loopback(bool enable)
{
	nsp_halt_loopback = enable;
}

TEE_Result qcom_clock_enable_pas(enum qcom_clk_group group)
{
	TEE_Result res = TEE_ERROR_BAD_PARAMETERS;

	if (group >= QCOM_CLKS_MAX)
		return res;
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
	if (group == QCOM_CLKS_LPASS)
		return lpass_start();
	if (group == QCOM_CLKS_TURING)
		return turing_start();

	return TEE_SUCCESS;
}

/*
 * Stop the HCP tile buffer fetch, the only VAPSS bus master, when its power
 * domain is on, so that nothing is in flight through it when the subsystem
 * restarts.
 */
static void turing_vapss_halt(vaddr_t turing)
{
	if (!(io_read32(turing + TURING_VAPSS_GDSR) & VAPSS_GDSR_PWR_ON_STATUS))
		return;

	if (qcom_clock_enable_cbc(turing + TURING_VAPSS_HCP_AHBS_CBCR)) {
		EMSG("VAPSS HCP AHB clock did not start");
		return;
	}

	io_setbits32(turing + TURING_HCP_TBF_CORE_CFG1,
		     TBF_CORE_FORCE_CLK_HALT);
}

/*
 * Halt the CDSP and VAPSS bus masters, then put the subsystem back in reset
 * through the AOSS compute restart, with the compute PDC in sync reset, the
 * Turing configuration bus disconnected and the alternate reset bypassed so
 * that the restart reaches the whole subsystem.
 *
 * The CDSP is not woken first when it is power collapsed: a collapsed QDSP6
 * has no outstanding transactions and acknowledges the halt at once.
 *
 * Once SPEL has started on the NSP, the compute PDC power control override
 * parks its NSP power FSM first so that SPEL cannot reach the NSP during the
 * restart. The override is left set, as the downstream TZ does. The SPEL
 * clock branch in the AOSS clock controller is not read first: that aborts
 * from the secure world.
 */
static TEE_Result turing_reset(void)
{
	vaddr_t gcc = map(GCC_BASE, GCC_SIZE);
	vaddr_t turing = map(TURING_BASE, TURING_SIZE);
	vaddr_t tcsr = map(TCSR_TURING_BASE, TCSR_TURING_SIZE);
	vaddr_t pdc = map(RPMH_PDC_COMPUTE_BASE, RPMH_PDC_COMPUTE_SIZE);
	vaddr_t aoss = map(AOSS_CC_RESTART_BASE, AOSS_CC_RESTART_SIZE);
	vaddr_t spel = map(SPEL_CONFIG_BASE, SPEL_CONFIG_SIZE);
	vaddr_t pdc_seq = map(RPMH_PDC_COMPUTE_SEQ_BASE,
			      RPMH_PDC_COMPUTE_SEQ_SIZE);
	vaddr_t cfg_ahb = gcc + GCC_TURING_CFG_AHB_CBCR;
	uint32_t cfg_ahb_on = 0;
	uint32_t val = 0;
	TEE_Result res = TEE_SUCCESS;

	if (!gcc || !turing || !tcsr || !pdc || !aoss || !spel || !pdc_seq)
		return TEE_ERROR_GENERIC;

	val = io_read32(spel + SPEL_SYS_NSP_PWR_FSM_STATUS) &
	      SPEL_NSP_FSM_STATUS_MASK;
	if (val) {
		io_write32(pdc_seq + PDC_SEQ_PWR_CTRL_OVERRIDE_MASK,
			   PDC_SEQ_PWR_CTRL_SPEL);
		io_write32(pdc_seq + PDC_SEQ_PWR_CTRL_OVERRIDE_VAL,
			   PDC_SEQ_PWR_CTRL_SPEL);
		if (IO_READ32_POLL_TIMEOUT(spel + SPEL_SYS_NSP_PWR_FSM_STATUS,
					   val,
					   (val & SPEL_NSP_FSM_STATUS_MASK) ==
					   SPEL_NSP_FSM_PARKED, 1,
					   SPEL_PARK_TIMEOUT_US)) {
			EMSG("SPEL NSP FSM not parked (%#"PRIx32")", val);
			return TEE_ERROR_BUSY;
		}
	}

	cfg_ahb_on = io_read32(cfg_ahb) & CBCR_BRANCH_ENABLE_BIT;
	res = qcom_clock_enable_cbc(cfg_ahb);
	if (res) {
		EMSG("Turing configuration bus clock did not start");
		return res;
	}

	if (!(io_read32(tcsr + TCSR_TURING_PWR_ON) & TURING_PWR_ON))
		DMSG("CDSP power collapsed");
	io_setbits32(tcsr + TCSR_TURING_HALTREQ, TURING2SNOC_HALTREQ);
	if (IO_READ32_POLL_TIMEOUT(tcsr + TCSR_TURING_HALTACK, val,
				   val & TURING2SNOC_HALTACK, 5,
				   TURING_HALT_TIMEOUT_US))
		EMSG("CDSP bus master halt not acknowledged");
	turing_vapss_halt(turing);

	io_write32(turing + TURING_QDSP6SS_RET_CFG, QDSP6SS_RET_CFG_RESET);
	io_setbits32(turing + TURING_ALT_RESET_CTL, ALT_ARES_BYPASS);
	io_setbits32(pdc, COMPUTE_SYNC_RESET);
	io_clrbits32(cfg_ahb, CBCR_BRANCH_ENABLE_BIT);

	io_setbits32(aoss + AOSS_CC_COMPUTESS_RESTART, SS_RESTART);
	udelay(TURING_RESTART_HOLD_US);
	io_clrbits32(tcsr + TCSR_TURING_HALTREQ, TURING2SNOC_HALTREQ);
	io_clrbits32(pdc, COMPUTE_SYNC_RESET);
	io_clrbits32(aoss + AOSS_CC_COMPUTESS_RESTART, SS_RESTART);

	/* On failure RET_CFG and ALT_ARES_BYPASS stay set until a retry */
	res = qcom_clock_enable_cbc(cfg_ahb);
	if (res) {
		EMSG("Turing configuration bus clock did not restart");
		return res;
	}
	io_write32(turing + TURING_QDSP6SS_RET_CFG, 0);
	io_clrbits32(turing + TURING_ALT_RESET_CTL, ALT_ARES_BYPASS);
	dsb();
	if (!cfg_ahb_on)
		io_clrbits32(cfg_ahb, CBCR_BRANCH_ENABLE_BIT);

	return TEE_SUCCESS;
}

/* Isolate the LPICX NoC, asking again while it denies the request */
static void lpass_lpicx_isolate(vaddr_t lpicx)
{
	uint32_t val = 0;
	unsigned int i = 0;

	for (i = 0; i <= LPICX_ISOLATE_RETRIES; i++) {
		if (i) {
			io_write32(lpicx + TCSR_LPICX_QREQN, QREQN_RUN);
			udelay(10);
		}
		io_write32(lpicx + TCSR_LPICX_QREQN, 0);
		if (!IO_READ32_POLL_TIMEOUT(lpicx + TCSR_LPICX_QACCEPTN, val,
					    !(val & (QACCEPTN_RUN |
						     QACCEPTN_DENY)),
					    5, LPICX_ISOLATE_TIMEOUT_US))
			return;
		if (!(val & QACCEPTN_DENY))
			break;
	}

	EMSG("LPICX NoC isolation not accepted: %#"PRIx32, val);
}

/*
 * Halt the Q6 and the other LPASS bus masters and isolate the LPICX NoC,
 * then put the ADSP back in reset through the AOSS LPASS restart, with the
 * Q6 alternate reset included and the audio PDC and the LPASS host link in
 * sync reset. The restart only reaches the Q6 and the LPICX NoC while the
 * LPASS PDC power domain is on, so it is held on for the restart. A step
 * that fails is reported and the restart runs anyway.
 */
static TEE_Result lpass_reset(void)
{
	vaddr_t lpass = map(LPASS_BASE, LPASS_SIZE);
	vaddr_t tcsr = map(TCSR_LPASS_BASE, TCSR_LPASS_SIZE);
	vaddr_t lpicx = map(TCSR_LPICX_BASE, TCSR_LPICX_SIZE);
	vaddr_t pdc = map(RPMH_PDC_AUDIO_BASE, RPMH_PDC_AUDIO_SIZE);
	vaddr_t aoss = map(AOSS_CC_RESTART_BASE, AOSS_CC_RESTART_SIZE);
	vaddr_t link = map(LPASS_HOST_LINK_BASE, LPASS_HOST_LINK_SIZE);
	uint32_t vote = 0;
	uint32_t val = 0;

	if (!lpass || !tcsr || !lpicx || !pdc || !aoss || !link)
		return TEE_ERROR_GENERIC;

	vote = io_read32(lpass + LPASS_AON_CC_PDC_HM_RETENTION_VOTE);
	io_write32(lpass + LPASS_AON_CC_PDC_HM_RETENTION_VOTE,
		   vote | PDC_HM_SECURE_HW_CONTROL_OVERRIDE);
	if (IO_READ32_POLL_TIMEOUT(lpass + LPASS_AON_CC_PDC_HM_GDSCR, val,
				   val & GDSCR_PWR_ON, QCOM_CLK_POLL_DELAY_US,
				   QCOM_CLK_POLL_TIMEOUT_US))
		EMSG("LPASS PDC power domain off: %#"PRIx32, val);

	io_write32(tcsr + TCSR_LPASS_HALTREQ, LPASS_HALT_Q6);
	if (IO_READ32_POLL_TIMEOUT(tcsr + TCSR_LPASS_HALTACK, val,
				   val & LPASS_HALT_Q6, 5,
				   LPASS_Q6_HALT_TIMEOUT_US))
		EMSG("ADSP bus master halt not acknowledged");
	io_write32(tcsr + TCSR_LPASS_HALTREQ, LPASS_HALT_ALL);
	if (IO_READ32_POLL_TIMEOUT(tcsr + TCSR_LPASS_HALTACK, val,
				   (val & LPASS_HALT_ALL) == LPASS_HALT_ALL, 5,
				   LPASS_HALT_TIMEOUT_US))
		EMSG("LPASS bus master halts not acknowledged: %#"PRIx32, val);
	lpass_lpicx_isolate(lpicx);

	io_write32(tcsr + TCSR_LPASS_SSR_Q6_ALT_ARES_EN, 1);
	io_setbits32(link, LPASS_SYNC_REQ_CHL_RSIDE);
	io_setbits32(pdc, AUDIO_SYNC_RESET);
	io_setbits32(aoss + AOSS_CC_LPASS_RESTART, SS_RESTART);
	udelay(LPASS_RESTART_HOLD_US);
	io_setbits32(link, LPASS_SYNC_RSP_CHL_WSIDE);
	/* At least ten XO cycles */
	udelay(1);
	io_clrbits32(link, LPASS_SYNC_RSP_CHL_WSIDE);
	io_clrbits32(pdc, AUDIO_SYNC_RESET);

	io_write32(tcsr + TCSR_LPASS_HALTREQ, 0);
	io_write32(lpicx + TCSR_LPICX_QREQN, QREQN_RUN);
	io_write32(tcsr + TCSR_LPASS_SSR_Q6_ALT_ARES_EN, 0);
	io_clrbits32(aoss + AOSS_CC_LPASS_RESTART, SS_RESTART);
	io_clrbits32(link, LPASS_SYNC_REQ_CHL_RSIDE);
	udelay(LPASS_RESTART_SETTLE_US);
	io_write32(lpass + LPASS_AON_CC_PDC_HM_RETENTION_VOTE, vote);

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

	if (!res)
		setup_done[group] = false;

	return res;
}
