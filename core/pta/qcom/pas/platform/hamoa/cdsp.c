// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/clk_qcom.h>
#include <io.h>
#include <resource_table.h>
#include <stdint.h>
#include <util.h>

#include "cdsp.h"
#include "q6ss.h"

/*
 * Peripherals the CDSP reaches through its SMMU stream, identity mapped: the
 * X1E80100 "CDSP Q6 ELF" stage-2 aperture, plus SMEM.
 */
static const struct fw_rsc_devmem turing_mem_res[] = {
	{ .name = "gcc_pll", .flags = IOMMU_READ,
		.da = 0x00100000, .pa = 0x00100000, .len = 0x0000c000, },
	{ .name = "gcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00118000, .pa = 0x00118000, .len = 0x00001000, },
	{ .name = "gcc1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0011e000, .pa = 0x0011e000, .len = 0x00001000, },
	{ .name = "gcc2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00123000, .pa = 0x00123000, .len = 0x00001000, },
	{ .name = "gcc3", .flags = IOMMU_READ,
		.da = 0x00138000, .pa = 0x00138000, .len = 0x00001000, },
	{ .name = "gcc4", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00142000, .pa = 0x00142000, .len = 0x00001000, },
	{ .name = "gcc5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00145000, .pa = 0x00145000, .len = 0x00001000, },
	{ .name = "gcc6", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0015b000, .pa = 0x0015b000, .len = 0x00001000, },
	{ .name = "gcc7", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00162000, .pa = 0x00162000, .len = 0x00001000, },
	{ .name = "gcc8", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001a6000, .pa = 0x001a6000, .len = 0x00001000, },
	{ .name = "ipc_core", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00406000, .pa = 0x00406000, .len = 0x00001000, },
	{ .name = "ipc_core1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00446000, .pa = 0x00446000, .len = 0x00001000, },
	{ .name = "ipc_core2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00486000, .pa = 0x00486000, .len = 0x00001000, },
	{ .name = "ipc_config", .flags = IOMMU_READ,
		.da = 0x004fc000, .pa = 0x004fc000, .len = 0x00001000, },
	{ .name = "qtb_noc_nsp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00526000, .pa = 0x00526000, .len = 0x00007000, },
	{ .name = "nsp_cx_cpr3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0063c000, .pa = 0x0063c000, .len = 0x00004000, },
	{ .name = "rdpm_cx_rdpm__rdpm", .flags = IOMMU_WRITE,
		.da = 0x00640000, .pa = 0x00640000, .len = 0x00009000, },
	{ .name = "rdpm_mx_rdpm__rdpm", .flags = IOMMU_WRITE,
		.da = 0x00650000, .pa = 0x00650000, .len = 0x00009000, },
	{ .name = "rng_ee10_ee10_prng_sub", .flags = IOMMU_READ,
		.da = 0x010ca000, .pa = 0x010ca000, .len = 0x00001000, },
	{ .name = "mmss_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x017af000, .pa = 0x017af000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_mutex", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01f40000, .pa = 0x01f40000, .len = 0x00040000, },
	{ .name = "tcsr_tcsr_regs", .flags = IOMMU_READ,
		.da = 0x01fc0000, .pa = 0x01fc0000, .len = 0x00010000, },
	{ .name = "tcsr_tcsr_regs1", .flags = IOMMU_READ,
		.da = 0x01fd1000, .pa = 0x01fd1000, .len = 0x0001a000, },
	{ .name = "tcsr_tcsr_regs2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01feb000, .pa = 0x01feb000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs3", .flags = IOMMU_READ,
		.da = 0x01fec000, .pa = 0x01fec000, .len = 0x00004000, },
	{ .name = "rpmh_pdc_compute_compute", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0b2a0000, .pa = 0x0b2a0000, .len = 0x00010000, },
	{ .name = "rpmh_pdc_grp0_grp0_pdc_s", .flags = IOMMU_READ,
		.da = 0x0b5f0000, .pa = 0x0b5f0000, .len = 0x00001000, },
	{ .name = "rpmh_bcm_bcm_status", .flags = IOMMU_READ,
		.da = 0x0bbf0000, .pa = 0x0bbf0000, .len = 0x00002000, },
	{ .name = "rpmh_cprf_cprf", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c20a000, .pa = 0x0c20a000, .len = 0x00001000, },
	{ .name = "aoss_peripherals", .flags = IOMMU_READ,
		.da = 0x0c210000, .pa = 0x0c210000, .len = 0x00080000, },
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
	{ .name = "pmic_arb_mgpi", .flags = IOMMU_READ,
		.da = 0x0c406000, .pa = 0x0c406000, .len = 0x00011000, },
	{ .name = "spmi0_spmi_cfg_top", .flags = IOMMU_READ,
		.da = 0x0c42c000, .pa = 0x0c42c000, .len = 0x0000a000, },
	{ .name = "pmic_arb_core_registers_", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c440000, .pa = 0x0c440000, .len = 0x00080000, },
	{ .name = "spmi0_spmi_pic_owner", .flags = IOMMU_READ,
		.da = 0x0c4c0000, .pa = 0x0c4c0000, .len = 0x00020000, },
	{ .name = "tlmm", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0f000000, .pa = 0x0f000000, .len = 0x01000000, },
	{ .name = "qdss_csr", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10001000, .pa = 0x10001000, .len = 0x00002000, },
	{ .name = "qdss_in_fun0_in_fun0_cxa", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10041000, .pa = 0x10041000, .len = 0x00002000, },
	{ .name = "qdss_merg_fun_merg_fun_c", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10045000, .pa = 0x10045000, .len = 0x00002000, },
	{ .name = "qdss_etr_etr_cxtmc_r64w3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10048000, .pa = 0x10048000, .len = 0x00001000, },
	{ .name = "qdss_turing_apb_turing_t", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10980000, .pa = 0x10980000, .len = 0x00002000, },
	{ .name = "system_imem", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x146aa000, .pa = 0x146aa000, .len = 0x00001000, },
	{ .name = "qdss_stm", .flags = IOMMU_WRITE,
		.da = 0x16000000, .pa = 0x16000000, .len = 0x01000000, },
	{ .name = "tme_cpulayer_csr", .flags = IOMMU_READ,
		.da = 0x20c21000, .pa = 0x20c21000, .len = 0x00001000, },
	{ .name = "qfprom_corr", .flags = IOMMU_READ,
		.da = 0x221c2000, .pa = 0x221c2000, .len = 0x00001000, },
	{ .name = "fuse_controller_sw_range", .flags = IOMMU_READ,
		.da = 0x221c8000, .pa = 0x221c8000, .len = 0x00001000, },
	{ .name = "ddr_reg_ddr_ss_regs", .flags = IOMMU_READ,
		.da = 0x24080000, .pa = 0x24080000, .len = 0x00001000, },
	{ .name = "cdsp_bwmon_throttle_bwmo", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x240b8000, .pa = 0x240b8000, .len = 0x00001000, },
	{ .name = "llcc0_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2500a000, .pa = 0x2500a000, .len = 0x00001000, },
	{ .name = "llcc0_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25011000, .pa = 0x25011000, .len = 0x00001000, },
	{ .name = "llcc0_trp2", .flags = IOMMU_READ,
		.da = 0x25021000, .pa = 0x25021000, .len = 0x00001000, },
	{ .name = "llcc1_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2520a000, .pa = 0x2520a000, .len = 0x00001000, },
	{ .name = "llcc1_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25211000, .pa = 0x25211000, .len = 0x00001000, },
	{ .name = "llcc1_trp2", .flags = IOMMU_READ,
		.da = 0x25221000, .pa = 0x25221000, .len = 0x00001000, },
	{ .name = "llcc2_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2540a000, .pa = 0x2540a000, .len = 0x00001000, },
	{ .name = "llcc2_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25411000, .pa = 0x25411000, .len = 0x00001000, },
	{ .name = "llcc2_trp2", .flags = IOMMU_READ,
		.da = 0x25421000, .pa = 0x25421000, .len = 0x00001000, },
	{ .name = "llcc3_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2560a000, .pa = 0x2560a000, .len = 0x00001000, },
	{ .name = "llcc3_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25611000, .pa = 0x25611000, .len = 0x00001000, },
	{ .name = "llcc3_trp2", .flags = IOMMU_READ,
		.da = 0x25621000, .pa = 0x25621000, .len = 0x00001000, },
	{ .name = "llcc4_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2580a000, .pa = 0x2580a000, .len = 0x00001000, },
	{ .name = "llcc4_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25811000, .pa = 0x25811000, .len = 0x00001000, },
	{ .name = "llcc4_trp2", .flags = IOMMU_READ,
		.da = 0x25821000, .pa = 0x25821000, .len = 0x00001000, },
	{ .name = "llcc5_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25a0a000, .pa = 0x25a0a000, .len = 0x00001000, },
	{ .name = "llcc5_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25a11000, .pa = 0x25a11000, .len = 0x00001000, },
	{ .name = "llcc5_trp2", .flags = IOMMU_READ,
		.da = 0x25a21000, .pa = 0x25a21000, .len = 0x00001000, },
	{ .name = "llcc6_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25c0a000, .pa = 0x25c0a000, .len = 0x00001000, },
	{ .name = "llcc6_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25c11000, .pa = 0x25c11000, .len = 0x00001000, },
	{ .name = "llcc6_trp2", .flags = IOMMU_READ,
		.da = 0x25c21000, .pa = 0x25c21000, .len = 0x00001000, },
	{ .name = "llcc7_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25e0a000, .pa = 0x25e0a000, .len = 0x00001000, },
	{ .name = "llcc7_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25e11000, .pa = 0x25e11000, .len = 0x00001000, },
	{ .name = "llcc7_trp2", .flags = IOMMU_READ,
		.da = 0x25e21000, .pa = 0x25e21000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_ortrp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2600a000, .pa = 0x2600a000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_ortrp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x26011000, .pa = 0x26011000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_ortrp2", .flags = IOMMU_READ,
		.da = 0x26021000, .pa = 0x26021000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_andtrp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2620a000, .pa = 0x2620a000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_andtrp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x26211000, .pa = 0x26211000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_andtrp2", .flags = IOMMU_READ,
		.da = 0x26221000, .pa = 0x26221000, .len = 0x00001000, },
	{ .name = "turing_nsp_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x320cc000, .pa = 0x320cc000, .len = 0x00003000, },
	{ .name = "turing_vapss_noc_vapss_n", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x322fa000, .pa = 0x322fa000, .len = 0x00001000, },
	{ .name = "cmd_db", .flags = IOMMU_READ,
		.da = 0x81c60000, .pa = 0x81c60000, .len = 0x00020000, },
	{ .name = "smem", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0xffe00000, .pa = 0xffe00000, .len = 0x00200000, },
};

static vaddr_t turing_base(struct qcom_pas_data *data)
{
	return io_pa_or_va(&data->base, data->size);
}

static TEE_Result cdsp_dtb_start(struct qcom_pas_data *data)
{
	vaddr_t base = turing_base(data);

	if (!base)
		return TEE_ERROR_GENERIC;

	return q6ss_set_dtb_params(base + TURING_QDSP6SS, data->fw_base,
				   data->fw_size);
}

static TEE_Result cdsp_fw_start(struct qcom_pas_data *data)
{
	vaddr_t base = turing_base(data);

	if (!base)
		return TEE_ERROR_GENERIC;

	q6ss_set_boot_addr(base + TURING_QDSP6SS, data->fw_base);

	/* PLL, core clock and core start follow the boot FSM */
	return q6ss_boot(base + TURING_QDSP6SS, false);
}

/*
 * The PAS core shuts the image down first (depends_on), which resets the
 * subsystem; the next DTB stage sets the clocks up again.
 */
static TEE_Result cdsp_dtb_shutdown(struct qcom_pas_data *data __unused)
{
	return TEE_SUCCESS;
}

const struct qcom_pas_ops cdsp_dtb_ops = {
	.fw_start = cdsp_dtb_start,
	.fw_shutdown = cdsp_dtb_shutdown,
};

const struct qcom_pas_ops cdsp_ops = {
	.fw_start = cdsp_fw_start,
	.devmem = turing_mem_res,
	.devmem_num = ARRAY_SIZE(turing_mem_res),
};
