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

#include "clock_group.h"

/*
 * clk.c registers GCC_BASE MEM_AREA_IO_NSEC; map it secure like the other
 * Turing windows, phys_to_virt_io() prefers MEM_AREA_IO_SEC entries.
 */
register_phys_mem(MEM_AREA_IO_SEC, GCC_BASE, GCC_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TURING_BASE, TURING_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, TCSR_TURING_BASE, TCSR_TURING_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_COMPUTE_BASE,
		  RPMH_PDC_COMPUTE_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, AOSS_CC_RESTART_BASE, AOSS_CC_RESTART_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, SPEL_CONFIG_BASE, SPEL_CONFIG_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, RPMH_PDC_COMPUTE_SEQ_BASE,
		  RPMH_PDC_COMPUTE_SEQ_SIZE);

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

/* The bus master halt gives up after 1 ms and the restart goes on */
#define TURING_HALT_TIMEOUT_US		1000
/* At least nine sleep clock cycles for the restart to propagate */
#define TURING_RESTART_HOLD_US		300
/* SPEL parks its NSP power FSM within 5 us of the PDC override */
#define SPEL_PARK_TIMEOUT_US		5

static bool setup_done[QCOM_CLKS_MAX];

static vaddr_t map(paddr_t pa, size_t size)
{
	struct io_pa_va io = { .pa = pa };

	return io_pa_or_va(&io, size);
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
	 * A restart must only halt the NSP requests, not run the GDS hardware
	 * control sequence, or the NSP bus misbehaves after it.
	 */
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

static TEE_Result taycan_eha_t_pll_enable(vaddr_t pll)
{
	uint32_t val = 0;

	if ((io_read32(pll + PLL_MODE) & PLL_MODE_OUTCTRL) &&
	    io_read32(pll + PLL_OPMODE) == PLL_OPMODE_RUN)
		return TEE_SUCCESS;

	io_write32(pll + PLL_L_VAL, TURING_Q6_PLL_L_VAL |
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
		EMSG("NSP Q6 PLL did not lock");
		return TEE_ERROR_TIMEOUT;
	}

	io_setbits32(pll + PLL_USER_CTL, PLL_USER_CTL_PLLOUT_MAIN_EN);
	io_setbits32(pll + PLL_MODE, PLL_MODE_OUTCTRL);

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

	res = taycan_eha_t_pll_enable(turing + TURING_QDSP6SS_PLL);
	if (res)
		return res;

	return qcom_clock_set_rate(cc + TURING_QDSP6SS_CORE_CFG_RCGR,
				   cc + TURING_QDSP6SS_CORE_CMD_RCGR,
				   Q6RCG_CFG_VALUE);
}

TEE_Result qcom_clock_enable_pas(enum qcom_clk_group group)
{
	TEE_Result res = TEE_ERROR_BAD_PARAMETERS;

	if (group >= QCOM_CLKS_MAX)
		return res;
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
