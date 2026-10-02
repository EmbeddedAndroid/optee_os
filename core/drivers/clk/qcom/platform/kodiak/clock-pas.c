// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) 2025, Linaro Ltd
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/clk.h>
#include <drivers/clk_qcom.h>
#include <io.h>
#include <kernel/delay.h>
#include <malloc.h>
#include <mm/core_memprot.h>
#include <mm/core_mmu.h>
#include <platform_config.h>
#include <stdint.h>
#include <trace.h>

#include "clock_group.h"

register_phys_mem(MEM_AREA_IO_NSEC, AOSS_CC_BASE, AOSS_CC_SIZE);
register_phys_mem(MEM_AREA_IO_NSEC, RPMH_PDC_GLOBAL_BASE, RPMH_PDC_GLOBAL_SIZE);
register_phys_mem(MEM_AREA_IO_NSEC, TCSR_MUTEX_BASE, TCSR_MUTEX_SIZE);

/* A QDSP6 in a bad state may never acknowledge a halt request. */
#define HALT_ACK_TIMEOUT_US			1000000

static inline bool vapss_gdscr_pwr_on(uint32_t val)
{
	return val & VAPSS_GDSCR_PWR_ON_MASK;
}

static inline bool vapss_gdscr_pwr_off(uint32_t val)
{
	return !vapss_gdscr_pwr_on(val);
}

static inline bool vapss_cfg_gdscr_pwr_up_complete(uint32_t val)
{
	return val & VAPSS_CFG_GDSCR_PWR_UP_COMPLETE_MASK;
}

static inline bool vapss_gds_hw_state_idle(uint32_t val)
{
	uint32_t state = (val & VAPSS_GDS_HW_STATE_MASK) >>
		VAPSS_GDS_HW_STATE_SHIFT;

	return state == 0;
}

static inline bool vapss_gds_hw_state_powerup_wait(uint32_t val)
{
	uint32_t state = (val & VAPSS_GDS_HW_STATE_MASK) >>
		VAPSS_GDS_HW_STATE_SHIFT;

	/* ready to power up */
	return state == 0xA;
}

static int compute_cc_enable(void)
{
	struct io_pa_va turing_cc_io = { .pa = TURING_BASE + TURING_CC_OFFSET };
	vaddr_t cc_base = io_pa_or_va(&turing_cc_io, TURING_CC_SIZE);
	int res = 0;

	io_clrbits32(cc_base + TURING_Q6SS_Q6_AXIM_CLK, CBCR_BRANCH_ENABLE_BIT);
	io_setbits32(cc_base + TURING_Q6SS_Q6_AXIM_CLK, CBCR_HW_CTL_ENABLE_BIT);
	io_setbits32(cc_base + TURING_CENG_CLK, CBCR_HW_CTL_ENABLE_BIT);
	io_clrbits32(cc_base + TURING_NSPNOC_CLK, CBCR_HW_CTL_ENABLE_BIT);

	res = qcom_clock_enable_cbc(cc_base + TURING_Q6SS_AHBS_AON_CLK);
	if (res)
		return res;

	/* Retention flop initialization sequence */

	io_clrbits32(cc_base + TURING_VAPSS_GDSCR,
		     VAPSS_GDSCR_SW_COLLAPSE_MASK);

	REG_POLL_TIMEOUT(cc_base + TURING_VAPSS_GDSCR,
			 QCOM_CLK_POLL_TIMEOUT_US, QCOM_CLK_POLL_DELAY_US,
			 &res, vapss_gdscr_pwr_on);
	if (res)
		return res;

	REG_POLL_TIMEOUT(cc_base + TURING_VAPSS_CFG_GDSCR,
			 QCOM_CLK_POLL_TIMEOUT_US, QCOM_CLK_POLL_DELAY_US, &res,
			 vapss_cfg_gdscr_pwr_up_complete);
	if (res)
		return res;

	REG_POLL_TIMEOUT(cc_base + TURING_VAPSS_GDS_HW_CTRL,
			 QCOM_CLK_POLL_TIMEOUT_US, QCOM_CLK_POLL_DELAY_US,
			 &res, vapss_gds_hw_state_idle);
	if (res)
		return res;

	io_setbits32(cc_base + TURING_VAPSS_GDSCR,
		     VAPSS_GDSCR_RETAIN_FF_ENABLE_MASK);

	io_setbits32(cc_base + TURING_VAPSS_GDSCR,
		     VAPSS_GDSCR_SW_COLLAPSE_MASK);

	REG_POLL_TIMEOUT(cc_base + TURING_VAPSS_GDSCR,
			 QCOM_CLK_POLL_TIMEOUT_US, QCOM_CLK_POLL_DELAY_US,
			 &res, vapss_gdscr_pwr_off);
	if (res)
		return res;

	REG_POLL_TIMEOUT(cc_base + TURING_VAPSS_GDS_HW_CTRL,
			 QCOM_CLK_POLL_TIMEOUT_US, QCOM_CLK_POLL_DELAY_US,
			 &res, vapss_gds_hw_state_powerup_wait);
	if (res)
		return res;

	return 0;
}

static int lpass_gdsc_enable(void)
{
	struct io_pa_va gdsc_io = { .pa = LPASS_BASE + LPASS_GDSC_OFFSET };
	vaddr_t gdsc_base = io_pa_or_va(&gdsc_io, LPASS_GDSC_SIZE);
	int res = 0;

	res = qcom_clock_enable_cbc(gdsc_base + TOP_CC_AGGNOC_MPU_LS_CLK);
	if (res)
		return res;

	return qcom_clock_enable_cbc(gdsc_base + TOP_CC_LPI_Q6_AXIM_HS_CLK);
}

TEE_Result qcom_clock_enable_pas_processor(enum qcom_clk_group group __unused)
{
	/* The DSP core is released entirely within the PTA fw_start path. */
	return TEE_SUCCESS;
}

/*
 * Halt the bus master ports of a powered QDSP6 that is not idle, so that a
 * subsystem restart does not cut off its transactions; @halt is the TCSR
 * halt block of the subsystem.
 */
static void halt_q6_master(vaddr_t halt, uint32_t pwr_on)
{
	uint64_t timeout = 0;

	if (!(io_read32(halt + pwr_on) & TCSR_HALT_BIT) ||
	    (io_read32(halt + TCSR_MASTER_IDLE) & TCSR_HALT_BIT))
		return;

	io_setbits32(halt + TCSR_HALTREQ, TCSR_HALT_BIT);

	timeout = timeout_init_us(HALT_ACK_TIMEOUT_US);
	while (!(io_read32(halt + TCSR_HALTACK) & TCSR_HALT_BIT)) {
		if (timeout_elapsed(timeout)) {
			EMSG("QDSP6 halt not acknowledged");
			return;
		}
		udelay(5);
	}
}

/*
 * Put LPASS through a subsystem restart (AOSS_CC_LPASS_RESTART and the audio
 * PDC sync reset), so that a stopped or crashed ADSP boots again from reset.
 */
static TEE_Result lpass_reset_processor(void)
{
	struct io_pa_va gcc_io = { .pa = GCC_BASE };
	vaddr_t gcc_base = io_pa_or_va(&gcc_io, GCC_SIZE);
	struct io_pa_va lpass_io = { .pa = LPASS_BASE };
	vaddr_t lpass_base = io_pa_or_va(&lpass_io, LPASS_SIZE);
	struct io_pa_va aoss_io = { .pa = AOSS_CC_BASE };
	vaddr_t aoss_cc = io_pa_or_va(&aoss_io, AOSS_CC_SIZE);
	struct io_pa_va pdc_io = { .pa = RPMH_PDC_GLOBAL_BASE };
	vaddr_t pdc = io_pa_or_va(&pdc_io, RPMH_PDC_GLOBAL_SIZE);
	struct io_pa_va tcsr_io = { .pa = TCSR_MUTEX_BASE };
	vaddr_t tcsr = io_pa_or_va(&tcsr_io, TCSR_MUTEX_SIZE);
	TEE_Result res = TEE_SUCCESS;

	if (!gcc_base || !lpass_base || !aoss_cc || !pdc || !tcsr)
		return TEE_ERROR_GENERIC;

	/* The QDSP6SS registers are reachable only with this branch on */
	res = qcom_clock_enable_cbc(gcc_base + GCC_CFG_NOC_LPASS_CLK);
	if (res)
		return res;

	/* Reset the retention flops with the core */
	io_setbits32(lpass_base + LPASS_QDSP6SS_OFFSET + QDSP6SS_RET_CFG,
		     QDSP6SS_RET_CFG_RET_ARES_ENA_BIT);

	halt_q6_master(tcsr + TCSR_LPASS_HALT, TCSR_LPASS_PWR_ON);

	io_setbits32(pdc + RPMH_PDC_SYNC_RESET, PDC_SYNC_RESET_AUDIO_BIT);
	io_setbits32(aoss_cc + AOSS_CC_LPASS_RESTART, AOSS_CC_SS_RESTART_BIT);
	dsb();
	udelay(200);

	io_clrbits32(pdc + RPMH_PDC_SYNC_RESET, PDC_SYNC_RESET_AUDIO_BIT);
	io_clrbits32(aoss_cc + AOSS_CC_LPASS_RESTART, AOSS_CC_SS_RESTART_BIT);
	dsb();
	udelay(200);

	io_clrbits32(tcsr + TCSR_LPASS_HALT + TCSR_HALTREQ, TCSR_HALT_BIT);
	mdelay(10);

	return TEE_SUCCESS;
}

/*
 * Put the Turing subsystem through a restart (AOSS_CC_COMPUTESS_RESTART and
 * the compute PDC sync reset), so that a stopped or crashed CDSP boots again
 * from reset.
 */
static TEE_Result cdsp_reset_processor(void)
{
	struct io_pa_va gcc_io = { .pa = GCC_BASE };
	vaddr_t gcc_base = io_pa_or_va(&gcc_io, GCC_SIZE);
	struct io_pa_va turing_io = { .pa = TURING_BASE };
	vaddr_t turing_base = io_pa_or_va(&turing_io, TURING_SIZE);
	struct io_pa_va aoss_io = { .pa = AOSS_CC_BASE };
	vaddr_t aoss_cc = io_pa_or_va(&aoss_io, AOSS_CC_SIZE);
	struct io_pa_va pdc_io = { .pa = RPMH_PDC_GLOBAL_BASE };
	vaddr_t pdc = io_pa_or_va(&pdc_io, RPMH_PDC_GLOBAL_SIZE);
	struct io_pa_va tcsr_io = { .pa = TCSR_MUTEX_BASE };
	vaddr_t tcsr = io_pa_or_va(&tcsr_io, TCSR_MUTEX_SIZE);
	TEE_Result res = TEE_SUCCESS;

	if (!gcc_base || !turing_base || !aoss_cc || !pdc || !tcsr)
		return TEE_ERROR_GENERIC;

	/* The QDSP6SS registers are reachable only with this branch on */
	res = qcom_clock_enable_cbc(gcc_base + GCC_TURING_CFG_AHB_CLK);
	if (res)
		return res;

	/* Reset the retention flops with the core */
	io_setbits32(turing_base + TURING_QDSP6SS_OFFSET + QDSP6SS_RET_CFG,
		     QDSP6SS_RET_CFG_RET_ARES_ENA_BIT);

	/* Disconnect the SWAY NIU socket to stop config NoC traffic */
	io_clrbits32(gcc_base + GCC_TURING_CFG_AHB_CLK, CBCR_BRANCH_ENABLE_BIT);

	halt_q6_master(tcsr + TCSR_TURING_HALT, TCSR_TURING_PWR_ON);

	io_setbits32(pdc + RPMH_PDC_SYNC_RESET, PDC_SYNC_RESET_COMPUTE_BIT);
	io_setbits32(aoss_cc + AOSS_CC_COMPUTESS_RESTART,
		     AOSS_CC_SS_RESTART_BIT);
	dsb();
	udelay(200);

	io_clrbits32(tcsr + TCSR_TURING_HALT + TCSR_HALTREQ, TCSR_HALT_BIT);
	mdelay(10);

	io_clrbits32(pdc + RPMH_PDC_SYNC_RESET, PDC_SYNC_RESET_COMPUTE_BIT);
	io_clrbits32(aoss_cc + AOSS_CC_COMPUTESS_RESTART,
		     AOSS_CC_SS_RESTART_BIT);
	dsb();
	udelay(200);

	return TEE_SUCCESS;
}

TEE_Result qcom_clock_pas_reset(enum qcom_clk_group group)
{
	switch (group) {
	case QCOM_CLKS_LPASS:
		return lpass_reset_processor();
	case QCOM_CLKS_TURING:
		return cdsp_reset_processor();
	default:
		return TEE_ERROR_NOT_SUPPORTED;
	}
}

TEE_Result qcom_clock_enable_pas(enum qcom_clk_group group)
{
	struct io_pa_va base = { .pa = GCC_BASE };
	vaddr_t gcc_base = io_pa_or_va(&base, GCC_SIZE);
	TEE_Result res = TEE_ERROR_GENERIC;

	switch (group) {
	case QCOM_CLKS_WPSS:
		res = qcom_clock_enable_cbc(gcc_base + GCC_WPSS_AHB_CLK);
		if (res)
			goto timeout;
		res = qcom_clock_enable_cbc(gcc_base +
					    GCC_WPSS_AHB_BDG_MST_CLK);
		if (res)
			goto timeout;
		res = qcom_clock_enable_cbc(gcc_base + GCC_WPSS_RSCP_CLK);
		if (res)
			goto timeout;
		break;
	case QCOM_CLKS_TURING:
		res = qcom_clock_enable_cbc(gcc_base + GCC_TURING_CFG_AHB_CLK);
		if (res)
			goto timeout;
		res = compute_cc_enable();
		if (res)
			goto timeout;
		break;
	case QCOM_CLKS_LPASS:
		res = qcom_clock_enable_cbc(gcc_base + GCC_CFG_NOC_LPASS_CLK);
		if (res)
			goto timeout;
		res = lpass_gdsc_enable();
		if (res)
			goto timeout;
		break;
	default:
		EMSG("Unsupported clock group %d\n", group);
		return TEE_ERROR_BAD_PARAMETERS;
	}

	return TEE_SUCCESS;
timeout:
	EMSG("Timeout trying to enable clock group %d\n", group);
	return TEE_ERROR_TIMEOUT;
}
