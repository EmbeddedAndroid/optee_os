// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/clk_qcom.h>
#include <drivers/qcom_qdsp6ss.h>
#include <io.h>
#include <resource_table.h>
#include <stdint.h>
#include <util.h>

#include "cdsp.h"
#include "q6ss.h"

/*
 * Peripherals the CDSP reaches through its SMMU stream, identity mapped: the
 * Glymur "CDSP Q6 ELF" stage-2 aperture, plus SMEM.
 */
static const struct fw_rsc_devmem turing_mem_res[] = {
	{ .name = "gcc_pll", .flags = IOMMU_READ,
		.da = 0x00100000, .pa = 0x00100000, .len = 0x00014000, },
	{ .name = "gcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00128000, .pa = 0x00128000, .len = 0x00001000, },
	{ .name = "gcc1", .flags = IOMMU_READ,
		.da = 0x00134000, .pa = 0x00134000, .len = 0x00001000, },
	{ .name = "gcc2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00139000, .pa = 0x00139000, .len = 0x00001000, },
	{ .name = "gcc3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0016b000, .pa = 0x0016b000, .len = 0x00001000, },
	{ .name = "gcc4", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00187000, .pa = 0x00187000, .len = 0x00001000, },
	{ .name = "gcc5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001b3000, .pa = 0x001b3000, .len = 0x00002000, },
	{ .name = "gcc6", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001c5000, .pa = 0x001c5000, .len = 0x00001000, },
	{ .name = "gcc7", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001d7000, .pa = 0x001d7000, .len = 0x00001000, },
	{ .name = "gcc8", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001e7000, .pa = 0x001e7000, .len = 0x00001000, },
	{ .name = "nsp_qtb_qtb_noc_nsp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00526000, .pa = 0x00526000, .len = 0x00007000, },
	{ .name = "nsphmx_cpr3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00634000, .pa = 0x00634000, .len = 0x00004000, },
	{ .name = "nsp_cx_cpr3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0063c000, .pa = 0x0063c000, .len = 0x00004000, },
	{ .name = "rdpm_cx_rdpm__rdpm", .flags = IOMMU_WRITE,
		.da = 0x00640000, .pa = 0x00640000, .len = 0x00009000, },
	{ .name = "rdpm_mx_rdpm__rdpm", .flags = IOMMU_WRITE,
		.da = 0x00650000, .pa = 0x00650000, .len = 0x00009000, },
	{ .name = "nsp_throttle_throttle_bw", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0100a000, .pa = 0x0100a000, .len = 0x00001000, },
	{ .name = "rng_ee10_ee10_soc_qrng_s", .flags = IOMMU_READ,
		.da = 0x010ca000, .pa = 0x010ca000, .len = 0x00001000, },
	{ .name = "mmnoc_cfg", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x017b6000, .pa = 0x017b6000, .len = 0x00001000, },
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
	{ .name = "tcsr_tcsr_regs5", .flags = IOMMU_READ,
		.da = 0x01ff9000, .pa = 0x01ff9000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs6", .flags = IOMMU_READ,
		.da = 0x01ffd000, .pa = 0x01ffd000, .len = 0x00001000, },
	{ .name = "ipc_core", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03e03000, .pa = 0x03e03000, .len = 0x00001000, },
	{ .name = "ipc_core1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03e41000, .pa = 0x03e41000, .len = 0x00001000, },
	{ .name = "ipc_core2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03e81000, .pa = 0x03e81000, .len = 0x00001000, },
	{ .name = "rpmh_pdc_compute_compute", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0b2b0000, .pa = 0x0b2b0000, .len = 0x00010000, },
	{ .name = "rpmh_pdc_grp0_grp0_pdc_s", .flags = IOMMU_READ,
		.da = 0x0b5f9000, .pa = 0x0b5f9000, .len = 0x00001000, },
	{ .name = "rpmh_bcm_bcm_status", .flags = IOMMU_READ,
		.da = 0x0bbf0000, .pa = 0x0bbf0000, .len = 0x00002000, },
	{ .name = "rpmh_cprf_cprf", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c20a000, .pa = 0x0c20a000, .len = 0x00002000, },
	{ .name = "aoss_peripherals", .flags = IOMMU_READ,
		.da = 0x0c210000, .pa = 0x0c210000, .len = 0x00080000, },
	{ .name = "aop_ss_msg_ram_drv3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c303000, .pa = 0x0c303000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv7", .flags = IOMMU_READ,
		.da = 0x0c307000, .pa = 0x0c307000, .len = 0x00009000, },
	{ .name = "aop_ss_msg_ram_drv28", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c31c000, .pa = 0x0c31c000, .len = 0x00002000, },
	{ .name = "pmic_arb_core", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c400000, .pa = 0x0c400000, .len = 0x00003000, },
	{ .name = "pmic_arb_core_registers", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c4c0000, .pa = 0x0c4c0000, .len = 0x00100000, },
	{ .name = "spel_dma_wrapper", .flags = IOMMU_READ,
		.da = 0x0ef39000, .pa = 0x0ef39000, .len = 0x00002000, },
	{ .name = "spel_telemetry", .flags = IOMMU_READ,
		.da = 0x0ef3c000, .pa = 0x0ef3c000, .len = 0x00001000, },
	{ .name = "spel_apps_config", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0ef3d000, .pa = 0x0ef3d000, .len = 0x00001000, },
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
	{ .name = "qdss_turing_apb_turing_t1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x11185000, .pa = 0x11185000, .len = 0x00002000, },
	{ .name = "system_imem", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x14680000, .pa = 0x14680000, .len = 0x00001000, },
	{ .name = "qdss_tcm", .flags = IOMMU_WRITE,
		.da = 0x16000000, .pa = 0x16000000, .len = 0x01000000, },
	{ .name = "ddr_reg_glb_and_bcast_dd", .flags = IOMMU_READ,
		.da = 0x20280000, .pa = 0x20280000, .len = 0x00001000, },
	{ .name = "mach9_glb_or_bcast_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2040a000, .pa = 0x2040a000, .len = 0x00001000, },
	{ .name = "mach9_glb_or_bcast_llcc1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x20411000, .pa = 0x20411000, .len = 0x00001000, },
	{ .name = "mach9_glb_and_bcast_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2060a000, .pa = 0x2060a000, .len = 0x00001000, },
	{ .name = "mach9_glb_and_bcast_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x20611000, .pa = 0x20611000, .len = 0x00001000, },
	{ .name = "mach9_glb_and_bcast_llcc2",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x20645000, .pa = 0x20645000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_0_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2180a000, .pa = 0x2180a000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_0_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x21811000, .pa = 0x21811000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_0_llcc2", .flags = IOMMU_READ,
		.da = 0x21841000, .pa = 0x21841000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_0_llcc3", .flags = IOMMU_READ,
		.da = 0x21864000, .pa = 0x21864000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_1_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x21a0a000, .pa = 0x21a0a000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_1_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x21a11000, .pa = 0x21a11000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_1_llcc2", .flags = IOMMU_READ,
		.da = 0x21a41000, .pa = 0x21a41000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_2_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x21c0a000, .pa = 0x21c0a000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_2_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x21c11000, .pa = 0x21c11000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_2_llcc2", .flags = IOMMU_READ,
		.da = 0x21c41000, .pa = 0x21c41000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_3_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x21e0a000, .pa = 0x21e0a000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_3_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x21e11000, .pa = 0x21e11000, .len = 0x00001000, },
	{ .name = "ddr_slice_0_mach9_3_llcc2", .flags = IOMMU_READ,
		.da = 0x21e41000, .pa = 0x21e41000, .len = 0x00001000, },
	{ .name = "ddr_slice_1_mach9_0_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2280a000, .pa = 0x2280a000, .len = 0x00001000, },
	{ .name = "ddr_slice_1_mach9_0_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x22811000, .pa = 0x22811000, .len = 0x00001000, },
	{ .name = "ddr_slice_1_mach9_0_llcc2", .flags = IOMMU_READ,
		.da = 0x22841000, .pa = 0x22841000, .len = 0x00001000, },
	{ .name = "ddr_slice_1_mach9_1_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x22a0a000, .pa = 0x22a0a000, .len = 0x00001000, },
	{ .name = "ddr_slice_1_mach9_1_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x22a11000, .pa = 0x22a11000, .len = 0x00001000, },
	{ .name = "ddr_slice_1_mach9_1_llcc2", .flags = IOMMU_READ,
		.da = 0x22a41000, .pa = 0x22a41000, .len = 0x00001000, },
	{ .name = "ddr_slice_1_mach9_2_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x22c0a000, .pa = 0x22c0a000, .len = 0x00001000, },
	{ .name = "ddr_slice_1_mach9_2_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x22c11000, .pa = 0x22c11000, .len = 0x00001000, },
	{ .name = "ddr_slice_1_mach9_2_llcc2", .flags = IOMMU_READ,
		.da = 0x22c41000, .pa = 0x22c41000, .len = 0x00001000, },
	{ .name = "ddr_slice_1_mach9_3_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x22e0a000, .pa = 0x22e0a000, .len = 0x00001000, },
	{ .name = "ddr_slice_1_mach9_3_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x22e11000, .pa = 0x22e11000, .len = 0x00001000, },
	{ .name = "ddr_slice_1_mach9_3_llcc2", .flags = IOMMU_READ,
		.da = 0x22e41000, .pa = 0x22e41000, .len = 0x00001000, },
	{ .name = "ddr_slice_2_mach9_0_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2380a000, .pa = 0x2380a000, .len = 0x00001000, },
	{ .name = "ddr_slice_2_mach9_0_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x23811000, .pa = 0x23811000, .len = 0x00001000, },
	{ .name = "ddr_slice_2_mach9_0_llcc2", .flags = IOMMU_READ,
		.da = 0x23841000, .pa = 0x23841000, .len = 0x00001000, },
	{ .name = "ddr_slice_2_mach9_1_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x23a0a000, .pa = 0x23a0a000, .len = 0x00001000, },
	{ .name = "ddr_slice_2_mach9_1_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x23a11000, .pa = 0x23a11000, .len = 0x00001000, },
	{ .name = "ddr_slice_2_mach9_1_llcc2", .flags = IOMMU_READ,
		.da = 0x23a41000, .pa = 0x23a41000, .len = 0x00001000, },
	{ .name = "ddr_slice_2_mach9_2_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x23c0a000, .pa = 0x23c0a000, .len = 0x00001000, },
	{ .name = "ddr_slice_2_mach9_2_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x23c11000, .pa = 0x23c11000, .len = 0x00001000, },
	{ .name = "ddr_slice_2_mach9_2_llcc2", .flags = IOMMU_READ,
		.da = 0x23c41000, .pa = 0x23c41000, .len = 0x00001000, },
	{ .name = "ddr_slice_2_mach9_3_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x23e0a000, .pa = 0x23e0a000, .len = 0x00001000, },
	{ .name = "ddr_slice_2_mach9_3_llcc1",
		.flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x23e11000, .pa = 0x23e11000, .len = 0x00001000, },
	{ .name = "ddr_slice_2_mach9_3_llcc2", .flags = IOMMU_READ,
		.da = 0x23e41000, .pa = 0x23e41000, .len = 0x00001000, },
	{ .name = "turing_nsp_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x320c9000, .pa = 0x320c9000, .len = 0x00003000, },
	{ .name = "tme_cpulayer_csr", .flags = IOMMU_READ,
		.da = 0x34c21000, .pa = 0x34c21000, .len = 0x00001000, },
	{ .name = "qfprom_corr", .flags = IOMMU_READ,
		.da = 0x361c2000, .pa = 0x361c2000, .len = 0x00001000, },
	{ .name = "fuse_controller_sw_range", .flags = IOMMU_READ,
		.da = 0x361c8000, .pa = 0x361c8000, .len = 0x00001000, },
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
	TEE_Result res = TEE_SUCCESS;

	if (!base)
		return TEE_ERROR_GENERIC;

	q6ss_set_boot_addr(base + TURING_QDSP6SS, data->fw_base);

	res = q6ss_boot_break(base + TURING_QDSP6SS);
	if (res)
		return res;

	/* The Q6 PLL and core clock are set up at the boot FSM break */
	res = qcom_clock_enable_pas_processor(data->clk_group);
	if (res)
		return res;

	return qcom_qdsp6ss_boot_fsm_resume(base + TURING_QDSP6SS,
					    QDSP6SS_BOOT_FSM_TIMEOUT_US);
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
