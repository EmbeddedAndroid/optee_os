// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/clk_qcom.h>
#include <drivers/qcom/chipinfo/chipinfo.h>
#include <drivers/qcom_qdsp6ss.h>
#include <io.h>
#include <resource_table.h>
#include <stdint.h>
#include <util.h>

#include "cdsp.h"
#include "pas_q6ss.h"
#include "q6ss.h"

/* Relative to TURING_BASE */
#define TURING_QDSP6SS			0x2300000

/*
 * Peripherals the CDSP reaches through its SMMU stream, identity mapped: the
 * SM8850 "CDSP Q6 ELF" stage-2 aperture, which includes the global sync
 * memory, plus SMEM.
 */
static const struct fw_rsc_devmem turing_mem_res[] = {
	{ .name = "gcc_pll", .flags = IOMMU_READ,
		.da = 0x00100000, .pa = 0x00100000, .len = 0x0000c000, },
	{ .name = "gcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00117000, .pa = 0x00117000, .len = 0x00002000, },
	{ .name = "gcc1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0011e000, .pa = 0x0011e000, .len = 0x00001000, },
	{ .name = "gcc2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00123000, .pa = 0x00123000, .len = 0x00001000, },
	{ .name = "gcc3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00129000, .pa = 0x00129000, .len = 0x00001000, },
	{ .name = "gcc4", .flags = IOMMU_READ,
		.da = 0x00138000, .pa = 0x00138000, .len = 0x00001000, },
	{ .name = "gcc5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00145000, .pa = 0x00145000, .len = 0x00001000, },
	{ .name = "gcc6", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0015b000, .pa = 0x0015b000, .len = 0x00001000, },
	{ .name = "gcc7", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00162000, .pa = 0x00162000, .len = 0x0018e000, },
	{ .name = "hmx_cpr3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00634000, .pa = 0x00634000, .len = 0x00004000, },
	{ .name = "nsp_cx_cpr3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0063c000, .pa = 0x0063c000, .len = 0x00004000, },
	{ .name = "nsp_throttle_throttle_bw", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00ffe000, .pa = 0x00ffe000, .len = 0x00001000, },
	{ .name = "rng_ee10_ee10_soc_qrng_s", .flags = IOMMU_READ,
		.da = 0x010ca000, .pa = 0x010ca000, .len = 0x00001000, },
	{ .name = "ipc_core", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01105000, .pa = 0x01105000, .len = 0x00001000, },
	{ .name = "ipc_core1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x011c2000, .pa = 0x011c2000, .len = 0x00001000, },
	{ .name = "ipc_core2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01282000, .pa = 0x01282000, .len = 0x00001000, },
	{ .name = "ipc_core3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01342000, .pa = 0x01342000, .len = 0x00001000, },
	{ .name = "ipc_core4", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01402000, .pa = 0x01402000, .len = 0x00001000, },
	{ .name = "mmss_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x017b1000, .pa = 0x017b1000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01f40000, .pa = 0x01f40000, .len = 0x00080000, },
	{ .name = "tcsr_tcsr_regs1", .flags = IOMMU_READ,
		.da = 0x01fc0000, .pa = 0x01fc0000, .len = 0x00010000, },
	{ .name = "tcsr_tcsr_regs2", .flags = IOMMU_READ,
		.da = 0x01fd1000, .pa = 0x01fd1000, .len = 0x0001a000, },
	{ .name = "tcsr_tcsr_regs3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01feb000, .pa = 0x01feb000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs4", .flags = IOMMU_READ,
		.da = 0x01fec000, .pa = 0x01fec000, .len = 0x00004000, },
	{ .name = "rpmh_pdc_compute_compute", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0b2c0000, .pa = 0x0b2c0000, .len = 0x00010000, },
	{ .name = "rpmh_pdc_grp0_seq_grp0_s", .flags = IOMMU_READ,
		.da = 0x0b5f9000, .pa = 0x0b5f9000, .len = 0x00001000, },
	{ .name = "rpmh_bcm_bcm_status", .flags = IOMMU_READ,
		.da = 0x0bbf0000, .pa = 0x0bbf0000, .len = 0x00002000, },
	{ .name = "rpmh_cprf_cprf", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c20a000, .pa = 0x0c20a000, .len = 0x00002000, },
	{ .name = "aoss_peripherals", .flags = IOMMU_READ,
		.da = 0x0c210000, .pa = 0x0c210000, .len = 0x00016000, },
	{ .name = "aoss_peripherals1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c226000, .pa = 0x0c226000, .len = 0x00001000, },
	{ .name = "aoss_peripherals2", .flags = IOMMU_READ,
		.da = 0x0c227000, .pa = 0x0c227000, .len = 0x00069000, },
	{ .name = "aop_ss_msg_ram_drv3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c330000, .pa = 0x0c330000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv7", .flags = IOMMU_READ,
		.da = 0x0c370000, .pa = 0x0c370000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv8", .flags = IOMMU_READ,
		.da = 0x0c380000, .pa = 0x0c380000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv9", .flags = IOMMU_READ,
		.da = 0x0c390000, .pa = 0x0c390000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv10", .flags = IOMMU_READ,
		.da = 0x0c3a0000, .pa = 0x0c3a0000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv11", .flags = IOMMU_READ,
		.da = 0x0c3b0000, .pa = 0x0c3b0000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv12", .flags = IOMMU_READ,
		.da = 0x0c3c0000, .pa = 0x0c3c0000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv13", .flags = IOMMU_READ,
		.da = 0x0c3d0000, .pa = 0x0c3d0000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv14", .flags = IOMMU_READ,
		.da = 0x0c3e0000, .pa = 0x0c3e0000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv15", .flags = IOMMU_READ,
		.da = 0x0c3f0000, .pa = 0x0c3f0000, .len = 0x00001000, },
	{ .name = "pmic_arb_core", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c400000, .pa = 0x0c400000, .len = 0x00003000, },
	{ .name = "pmic_arb_core_registers_", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c4c0000, .pa = 0x0c4c0000, .len = 0x00100000, },
	{ .name = "tlmm", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0f000000, .pa = 0x0f000000, .len = 0x01000000, },
	{ .name = "qdss_csr", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10001000, .pa = 0x10001000, .len = 0x00002000, },
	{ .name = "qdss_in_fun0_in_fun0_cxa", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10041000, .pa = 0x10041000, .len = 0x00001000, },
	{ .name = "qdss_repl64_repl64_cxatb", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10046000, .pa = 0x10046000, .len = 0x00001000, },
	{ .name = "qdss_etr_etr_cxtmc_r64w3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10048000, .pa = 0x10048000, .len = 0x00001000, },
	{ .name = "qdss_turing_apb_turing_t", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x11180000, .pa = 0x11180000, .len = 0x00003000, },
	{ .name = "qdss_turing_apb_turing_1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x11185000, .pa = 0x11185000, .len = 0x00002000, },
	{ .name = "system_imem", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x14680000, .pa = 0x14680000, .len = 0x00001000, },
	{ .name = "qdss_stm", .flags = IOMMU_WRITE,
		.da = 0x16000000, .pa = 0x16000000, .len = 0x01000000, },
	{ .name = "tme_cpulayer_csr", .flags = IOMMU_READ,
		.da = 0x20c02000, .pa = 0x20c02000, .len = 0x00001000, },
	{ .name = "qfprom_corr", .flags = IOMMU_READ,
		.da = 0x221c2000, .pa = 0x221c2000, .len = 0x00001000, },
	{ .name = "fuse_controller_sw_range", .flags = IOMMU_READ,
		.da = 0x221c8000, .pa = 0x221c8000, .len = 0x00001000, },
	{ .name = "turing_nsp_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x260c9000, .pa = 0x260c9000, .len = 0x00003000, },
	{ .name = "ddr_reg_ddr_ss_regs", .flags = IOMMU_READ,
		.da = 0x31080000, .pa = 0x31080000, .len = 0x00001000, },
	{ .name = "dpcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x310a0000, .pa = 0x310a0000, .len = 0x00008000, },
	{ .name = "gem_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31137000, .pa = 0x31137000, .len = 0x00001000, },
	{ .name = "gem_noc1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x311b7000, .pa = 0x311b7000, .len = 0x00001000, },
	{ .name = "mach9_0_llcc_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3180f000, .pa = 0x3180f000, .len = 0x00001000, },
	{ .name = "mach9_0_llcc_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31816000, .pa = 0x31816000, .len = 0x00001000, },
	{ .name = "mach9_0_llcc_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31822000, .pa = 0x31822000, .len = 0x00001000, },
	{ .name = "mach9_0_llcc_trp3", .flags = IOMMU_READ,
		.da = 0x31841000, .pa = 0x31841000, .len = 0x00001000, },
	{ .name = "mach9_0_llcc_common", .flags = IOMMU_READ,
		.da = 0x31864000, .pa = 0x31864000, .len = 0x00001000, },
	{ .name = "mach9_2_llcc_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c0f000, .pa = 0x31c0f000, .len = 0x00001000, },
	{ .name = "mach9_2_llcc_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c16000, .pa = 0x31c16000, .len = 0x00001000, },
	{ .name = "mach9_2_llcc_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c22000, .pa = 0x31c22000, .len = 0x00001000, },
	{ .name = "mach9_2_llcc_trp3", .flags = IOMMU_READ,
		.da = 0x31c41000, .pa = 0x31c41000, .len = 0x00001000, },
	{ .name = "mach9_1_llcc_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3280f000, .pa = 0x3280f000, .len = 0x00001000, },
	{ .name = "mach9_1_llcc_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32816000, .pa = 0x32816000, .len = 0x00001000, },
	{ .name = "mach9_1_llcc_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32822000, .pa = 0x32822000, .len = 0x00001000, },
	{ .name = "mach9_1_llcc_trp3", .flags = IOMMU_READ,
		.da = 0x32841000, .pa = 0x32841000, .len = 0x00001000, },
	{ .name = "mach9_3_llcc_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c0f000, .pa = 0x32c0f000, .len = 0x00001000, },
	{ .name = "mach9_3_llcc_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c16000, .pa = 0x32c16000, .len = 0x00001000, },
	{ .name = "mach9_3_llcc_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c22000, .pa = 0x32c22000, .len = 0x00001000, },
	{ .name = "mach9_3_llcc_trp3", .flags = IOMMU_READ,
		.da = 0x32c41000, .pa = 0x32c41000, .len = 0x00001000, },
	{ .name = "llcc_or_bcast_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3480f000, .pa = 0x3480f000, .len = 0x00001000, },
	{ .name = "llcc_or_bcast_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34816000, .pa = 0x34816000, .len = 0x00001000, },
	{ .name = "llcc_or_bcast_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34822000, .pa = 0x34822000, .len = 0x00001000, },
	{ .name = "llcc_or_bcast_trp3", .flags = IOMMU_READ,
		.da = 0x34841000, .pa = 0x34841000, .len = 0x00001000, },
	{ .name = "llcc_and_bcast_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c0f000, .pa = 0x34c0f000, .len = 0x00001000, },
	{ .name = "llcc_and_bcast_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c16000, .pa = 0x34c16000, .len = 0x00001000, },
	{ .name = "llcc_and_bcast_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c22000, .pa = 0x34c22000, .len = 0x00001000, },
	{ .name = "llcc_and_bcast_trp3", .flags = IOMMU_READ,
		.da = 0x34c41000, .pa = 0x34c41000, .len = 0x00001000, },
	{ .name = "llcc_and_bcast_common", .flags = IOMMU_READ,
		.da = 0x34c64000, .pa = 0x34c64000, .len = 0x00001000, },
	{ .name = "cmd_db", .flags = IOMMU_READ,
		.da = 0x81c60000, .pa = 0x81c60000, .len = 0x00020000, },
	{ .name = "smem", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x81d00000, .pa = 0x81d00000, .len = 0x00200000, },
	{ .name = "global_sync", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0xd7a00000, .pa = 0xd7a00000, .len = 0x00200000, },
};

/* Clocks set up or core started, and the subsystem not reset since */
static bool turing_needs_reset;

static vaddr_t turing_qdsp6ss(struct qcom_pas_data *data)
{
	vaddr_t base = io_pa_or_va(&data->base, data->size);

	return base ? base + TURING_QDSP6SS : 0;
}

static TEE_Result cdsp_fw_shutdown(struct qcom_pas_data *data)
{
	vaddr_t q6ss = turing_qdsp6ss(data);
	TEE_Result res = TEE_SUCCESS;

	if (!q6ss)
		return TEE_ERROR_GENERIC;

	q6ss_reset_retention(q6ss);
	res = qcom_clock_pas_reset(data->clk_group);
	if (!res)
		turing_needs_reset = false;

	return res;
}

static TEE_Result cdsp_dtb_start(struct qcom_pas_data *data)
{
	vaddr_t q6ss = turing_qdsp6ss(data);

	if (!q6ss)
		return TEE_ERROR_GENERIC;

	turing_needs_reset = true;

	return pas_q6ss_set_dtb_params(q6ss, data->fw_base, data->fw_size,
				       CHIPINFO_FAMILY_KAANAPALI);
}

/*
 * The NSP Q6 PLL and core clock are set up while the boot FSM waits at its
 * auto-break, so that the core never runs before them. The PAS core resets
 * the subsystem if this fails.
 */
static TEE_Result cdsp_fw_start(struct qcom_pas_data *data)
{
	vaddr_t q6ss = turing_qdsp6ss(data);
	TEE_Result res = TEE_SUCCESS;

	if (!q6ss)
		return TEE_ERROR_GENERIC;

	q6ss_set_boot_addr(q6ss, data->fw_base);

	res = q6ss_boot_to_break(q6ss);
	if (!res)
		res = qcom_clock_enable_pas_processor(data->clk_group);
	if (!res)
		res = qcom_qdsp6ss_boot_fsm_resume(q6ss,
						   QDSP6SS_BOOT_FSM_TIMEOUT_US);

	return res;
}

/*
 * The core runs this only once the image is down (depends_on). The image
 * shutdown and a failed start reset the subsystem; reset here only if
 * none did since the DTB stage.
 */
static TEE_Result cdsp_dtb_shutdown(struct qcom_pas_data *data)
{
	if (!turing_needs_reset)
		return TEE_SUCCESS;

	return cdsp_fw_shutdown(data);
}

const struct qcom_pas_ops cdsp_dtb_ops = {
	.fw_start = cdsp_dtb_start,
	.fw_shutdown = cdsp_dtb_shutdown,
};

const struct qcom_pas_ops cdsp_ops = {
	.fw_start = cdsp_fw_start,
	.fw_shutdown = cdsp_fw_shutdown,
	.devmem = turing_mem_res,
	.devmem_num = ARRAY_SIZE(turing_mem_res),
};
