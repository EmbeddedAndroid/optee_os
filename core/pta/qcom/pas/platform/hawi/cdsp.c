// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/clk_qcom.h>
#include <io.h>
#include <pta_qcom_pas.h>
#include <resource_table.h>
#include <stdint.h>
#include <trace.h>
#include <util.h>

#include "cdsp.h"
#include "q6ss.h"
#include "socinfo.h"

/* Relative to TURING_BASE */
#define TURING_Q6SS_RST_EVB_SEL		0x2081000
#define TURING_Q6SS_RST_EVB		0x2081004
#define TURING_QDSP6SS			0x2300000

#define RST_EVB_SEL_SECURE		BIT(0)
/* EVB holds bits 31:8 of the boot address in bits 27:4 */
#define RST_EVB_MASK			GENMASK_32(27, 4)
#define RST_EVB_ALIGN			0x100

/*
 * Peripherals the CDSP reaches through its SMMU stream, identity mapped: the
 * SM8975 "CDSP Q6 ELF" stage-2 aperture, which includes the global sync
 * memory, plus SMEM.
 */
static const struct fw_rsc_devmem turing_mem_res[] = {
	{ .name = "gcc_pll", .flags = IOMMU_READ,
		.da = 0x00100000, .pa = 0x00100000, .len = 0x0000d000, },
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
	{ .name = "nsp_throttle_0", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0103e000, .pa = 0x0103e000, .len = 0x00001000, },
	{ .name = "rng_ee10_soc_qrng", .flags = IOMMU_READ,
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
		.da = 0x03a20000, .pa = 0x03a20000, .len = 0x00080000, },
	{ .name = "tcsr_tcsr_regs1", .flags = IOMMU_READ,
		.da = 0x03aa0000, .pa = 0x03aa0000, .len = 0x00010000, },
	{ .name = "tcsr_tcsr_regs2", .flags = IOMMU_READ,
		.da = 0x03ab1000, .pa = 0x03ab1000, .len = 0x0001a000, },
	{ .name = "tcsr_tcsr_regs3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03acb000, .pa = 0x03acb000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs4", .flags = IOMMU_READ,
		.da = 0x03acc000, .pa = 0x03acc000, .len = 0x00004000, },
	{ .name = "tcsr_tcsr_regs5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ad0000, .pa = 0x03ad0000, .len = 0x00130000, },
	{ .name = "rpmh_pdc_compute_compute", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0b2c0000, .pa = 0x0b2c0000, .len = 0x00010000, },
	{ .name = "rpmh_pdc_grp0_seq_grp0_s", .flags = IOMMU_READ,
		.da = 0x0b5f9000, .pa = 0x0b5f9000, .len = 0x00001000, },
	{ .name = "rpmh_bcm_bcm_status", .flags = IOMMU_READ,
		.da = 0x0bbf0000, .pa = 0x0bbf0000, .len = 0x00002000, },
	{ .name = "rpmh_cprf_cprf", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c20a000, .pa = 0x0c20a000, .len = 0x00002000, },
	{ .name = "g_ctrl_cntr", .flags = IOMMU_READ,
		.da = 0x0c210000, .pa = 0x0c210000, .len = 0x00001000, },
	{ .name = "g_rd_cntr", .flags = IOMMU_READ,
		.da = 0x0c220000, .pa = 0x0c220000, .len = 0x00005000, },
	{ .name = "tsens3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c225000, .pa = 0x0c225000, .len = 0x00002000, },
	{ .name = "tsens5", .flags = IOMMU_READ,
		.da = 0x0c227000, .pa = 0x0c227000, .len = 0x00002000, },
	{ .name = "tsens0_tm", .flags = IOMMU_READ,
		.da = 0x0c22b000, .pa = 0x0c22b000, .len = 0x00007000, },
	{ .name = "vdd_llcccx_apm", .flags = IOMMU_READ,
		.da = 0x0c248000, .pa = 0x0c248000, .len = 0x00001000, },
	{ .name = "awsm", .flags = IOMMU_READ,
		.da = 0x0c250000, .pa = 0x0c250000, .len = 0x00001000, },
	{ .name = "aoss_misc", .flags = IOMMU_READ,
		.da = 0x0c260000, .pa = 0x0c260000, .len = 0x00003000, },
	{ .name = "mpm_power_state_hold", .flags = IOMMU_READ,
		.da = 0x0c264000, .pa = 0x0c264000, .len = 0x00007000, },
	{ .name = "mgpi_no_1", .flags = IOMMU_READ,
		.da = 0x0c270000, .pa = 0x0c270000, .len = 0x00001000, },
	{ .name = "mmcx_dither_regs", .flags = IOMMU_READ,
		.da = 0x0c277000, .pa = 0x0c277000, .len = 0x00003000, },
	{ .name = "swao_atid_dec", .flags = IOMMU_READ,
		.da = 0x0c280000, .pa = 0x0c280000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c303000, .pa = 0x0c303000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv7", .flags = IOMMU_READ,
		.da = 0x0c307000, .pa = 0x0c307000, .len = 0x00009000, },
	{ .name = "pmic_arb_core", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c400000, .pa = 0x0c400000, .len = 0x00003000, },
	{ .name = "pmic_arb_core_regs", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c4c0000, .pa = 0x0c4c0000, .len = 0x00100000, },
	{ .name = "spel_dma_0_spel_dma", .flags = IOMMU_READ,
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
	{ .name = "qdss_repl64_cxatb", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10046000, .pa = 0x10046000, .len = 0x00001000, },
	{ .name = "qdss_etr_etr_cxtmc_r64w3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10048000, .pa = 0x10048000, .len = 0x00001000, },
	{ .name = "qdss_turing_apb_turing_t", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x11181000, .pa = 0x11181000, .len = 0x00002000, },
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
		.da = 0x310bc000, .pa = 0x310bc000, .len = 0x00001000, },
	{ .name = "gem_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31159000, .pa = 0x31159000, .len = 0x00001000, },
	{ .name = "gem_noc1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3115b000, .pa = 0x3115b000, .len = 0x00001000, },
	{ .name = "gem_noc2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x311d9000, .pa = 0x311d9000, .len = 0x00001000, },
	{ .name = "gem_noc3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x311db000, .pa = 0x311db000, .len = 0x00001000, },
	{ .name = "machx_0_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3180f000, .pa = 0x3180f000, .len = 0x00001000, },
	{ .name = "machx_0_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31816000, .pa = 0x31816000, .len = 0x00001000, },
	{ .name = "machx_0_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31822000, .pa = 0x31822000, .len = 0x00001000, },
	{ .name = "machx_0_trp3", .flags = IOMMU_READ,
		.da = 0x31841000, .pa = 0x31841000, .len = 0x00001000, },
	{ .name = "machx_0_common", .flags = IOMMU_READ,
		.da = 0x31864000, .pa = 0x31864000, .len = 0x00001000, },
	{ .name = "machx_2_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c0f000, .pa = 0x31c0f000, .len = 0x00001000, },
	{ .name = "machx_2_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c16000, .pa = 0x31c16000, .len = 0x00001000, },
	{ .name = "machx_2_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c22000, .pa = 0x31c22000, .len = 0x00001000, },
	{ .name = "machx_2_trp3", .flags = IOMMU_READ,
		.da = 0x31c41000, .pa = 0x31c41000, .len = 0x00001000, },
	{ .name = "machx_1_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3280f000, .pa = 0x3280f000, .len = 0x00001000, },
	{ .name = "machx_1_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32816000, .pa = 0x32816000, .len = 0x00001000, },
	{ .name = "machx_1_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32822000, .pa = 0x32822000, .len = 0x00001000, },
	{ .name = "machx_1_trp3", .flags = IOMMU_READ,
		.da = 0x32841000, .pa = 0x32841000, .len = 0x00001000, },
	{ .name = "machx_3_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c0f000, .pa = 0x32c0f000, .len = 0x00001000, },
	{ .name = "machx_3_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c16000, .pa = 0x32c16000, .len = 0x00001000, },
	{ .name = "machx_3_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c22000, .pa = 0x32c22000, .len = 0x00001000, },
	{ .name = "machx_3_trp3", .flags = IOMMU_READ,
		.da = 0x32c41000, .pa = 0x32c41000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3480f000, .pa = 0x3480f000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34816000, .pa = 0x34816000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34822000, .pa = 0x34822000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c0f000, .pa = 0x34c0f000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c16000, .pa = 0x34c16000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c22000, .pa = 0x34c22000, .len = 0x00001000, },
	{ .name = "cmd_db", .flags = IOMMU_READ,
		.da = 0x81c60000, .pa = 0x81c60000, .len = 0x00020000, },
	{ .name = "smem", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x82700000, .pa = 0x82700000, .len = 0x00400000, },
	{ .name = "global_sync", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0xd7a00000, .pa = 0xd7a00000, .len = 0x00200000, },
};

DEFINE_RESOURCE_TABLE(TURING, ARRAY_SIZE(turing_mem_res));

/* The same for the SM8950, from its own stage-2 aperture */
static const struct fw_rsc_devmem maili_turing_mem_res[] = {
	{ .name = "gcc_pll", .flags = IOMMU_READ,
		.da = 0x00100000, .pa = 0x00100000, .len = 0x0000d000, },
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
	{ .name = "nsp_throttle_bwmon_bwmon", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0103e000, .pa = 0x0103e000, .len = 0x00001000, },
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
	{ .name = "mnoc_sf_service_network", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x017aa000, .pa = 0x017aa000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03a20000, .pa = 0x03a20000, .len = 0x00080000, },
	{ .name = "tcsr_tcsr_regs1", .flags = IOMMU_READ,
		.da = 0x03aa0000, .pa = 0x03aa0000, .len = 0x00010000, },
	{ .name = "tcsr_tcsr_regs2", .flags = IOMMU_READ,
		.da = 0x03ab1000, .pa = 0x03ab1000, .len = 0x0001a000, },
	{ .name = "tcsr_tcsr_regs3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03acb000, .pa = 0x03acb000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs4", .flags = IOMMU_READ,
		.da = 0x03acc000, .pa = 0x03acc000, .len = 0x00004000, },
	{ .name = "tcsr_tcsr_regs5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ad0000, .pa = 0x03ad0000, .len = 0x00007000, },
	{ .name = "tcsr_tcsr_regs6", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03adc000, .pa = 0x03adc000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs7", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ae0000, .pa = 0x03ae0000, .len = 0x00003000, },
	{ .name = "tcsr_tcsr_regs8", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03b0b000, .pa = 0x03b0b000, .len = 0x00008000, },
	{ .name = "rpmh_pdc_compute_compute", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0b2c0000, .pa = 0x0b2c0000, .len = 0x00010000, },
	{ .name = "rpmh_pdc_grp0_seq_grp0_s", .flags = IOMMU_READ,
		.da = 0x0b5f9000, .pa = 0x0b5f9000, .len = 0x00001000, },
	{ .name = "rpmh_bcm_bcm_status", .flags = IOMMU_READ,
		.da = 0x0bbf0000, .pa = 0x0bbf0000, .len = 0x00002000, },
	{ .name = "rpmh_cprf_cprf", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c20a000, .pa = 0x0c20a000, .len = 0x00002000, },
	{ .name = "g_ctrl_cntr", .flags = IOMMU_READ,
		.da = 0x0c210000, .pa = 0x0c210000, .len = 0x00001000, },
	{ .name = "g_rd_cntr", .flags = IOMMU_READ,
		.da = 0x0c220000, .pa = 0x0c220000, .len = 0x00005000, },
	{ .name = "tsens3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c225000, .pa = 0x0c225000, .len = 0x00002000, },
	{ .name = "tsens5", .flags = IOMMU_READ,
		.da = 0x0c227000, .pa = 0x0c227000, .len = 0x00002000, },
	{ .name = "tsens0_tm", .flags = IOMMU_READ,
		.da = 0x0c22b000, .pa = 0x0c22b000, .len = 0x00007000, },
	{ .name = "vdd_llcccx_apm", .flags = IOMMU_READ,
		.da = 0x0c248000, .pa = 0x0c248000, .len = 0x00001000, },
	{ .name = "awsm", .flags = IOMMU_READ,
		.da = 0x0c250000, .pa = 0x0c250000, .len = 0x00001000, },
	{ .name = "aoss_misc", .flags = IOMMU_READ,
		.da = 0x0c260000, .pa = 0x0c260000, .len = 0x00003000, },
	{ .name = "mpm_power_state_hold", .flags = IOMMU_READ,
		.da = 0x0c264000, .pa = 0x0c264000, .len = 0x00003000, },
	{ .name = "vdd_llccmx_apm", .flags = IOMMU_READ,
		.da = 0x0c268000, .pa = 0x0c268000, .len = 0x00003000, },
	{ .name = "mgpi_no_1", .flags = IOMMU_READ,
		.da = 0x0c270000, .pa = 0x0c270000, .len = 0x00001000, },
	{ .name = "mmcx_dither_regs", .flags = IOMMU_READ,
		.da = 0x0c277000, .pa = 0x0c277000, .len = 0x00003000, },
	{ .name = "swao_atid_dec", .flags = IOMMU_READ,
		.da = 0x0c280000, .pa = 0x0c280000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c303000, .pa = 0x0c303000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv7", .flags = IOMMU_READ,
		.da = 0x0c307000, .pa = 0x0c307000, .len = 0x00009000, },
	{ .name = "pmic_arb_core", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c400000, .pa = 0x0c400000, .len = 0x00003000, },
	{ .name = "pmic_arb_core_registers_", .flags = IOMMU_READ | IOMMU_WRITE,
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
		.da = 0x11181000, .pa = 0x11181000, .len = 0x00002000, },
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
		.da = 0x310bc000, .pa = 0x310bc000, .len = 0x00001000, },
	{ .name = "gem_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31159000, .pa = 0x31159000, .len = 0x00001000, },
	{ .name = "gem_noc1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x311d9000, .pa = 0x311d9000, .len = 0x00001000, },
	{ .name = "machx_0_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31816000, .pa = 0x31816000, .len = 0x00001000, },
	{ .name = "machx_0_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31822000, .pa = 0x31822000, .len = 0x00001000, },
	{ .name = "machx_0_trp2", .flags = IOMMU_READ,
		.da = 0x31841000, .pa = 0x31841000, .len = 0x00001000, },
	{ .name = "machx_0_common", .flags = IOMMU_READ,
		.da = 0x31864000, .pa = 0x31864000, .len = 0x00001000, },
	{ .name = "machx_2_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c16000, .pa = 0x31c16000, .len = 0x00001000, },
	{ .name = "machx_2_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c22000, .pa = 0x31c22000, .len = 0x00001000, },
	{ .name = "machx_2_trp2", .flags = IOMMU_READ,
		.da = 0x31c41000, .pa = 0x31c41000, .len = 0x00001000, },
	{ .name = "machx_1_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32816000, .pa = 0x32816000, .len = 0x00001000, },
	{ .name = "machx_1_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32822000, .pa = 0x32822000, .len = 0x00001000, },
	{ .name = "machx_1_trp2", .flags = IOMMU_READ,
		.da = 0x32841000, .pa = 0x32841000, .len = 0x00001000, },
	{ .name = "machx_3_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c16000, .pa = 0x32c16000, .len = 0x00001000, },
	{ .name = "machx_3_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c22000, .pa = 0x32c22000, .len = 0x00001000, },
	{ .name = "machx_3_trp2", .flags = IOMMU_READ,
		.da = 0x32c41000, .pa = 0x32c41000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34816000, .pa = 0x34816000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34822000, .pa = 0x34822000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c16000, .pa = 0x34c16000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c22000, .pa = 0x34c22000, .len = 0x00001000, },
	{ .name = "cmd_db", .flags = IOMMU_READ,
		.da = 0x81c60000, .pa = 0x81c60000, .len = 0x00020000, },
	{ .name = "smem", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x82700000, .pa = 0x82700000, .len = 0x00400000, },
	{ .name = "global_sync", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0xd7a00000, .pa = 0xd7a00000, .len = 0x00200000, },
};

DEFINE_RESOURCE_TABLE(MAILI_TURING, ARRAY_SIZE(maili_turing_mem_res));

/* Clocks set up or core started, and the subsystem not reset since */
static bool turing_needs_reset;

static vaddr_t turing_base(struct qcom_pas_data *data)
{
	return io_pa_or_va(&data->base, data->size);
}

/* Boot from @addr through the secure boot address, not the QDSP6SS one */
static TEE_Result cdsp_set_boot_addr(vaddr_t turing, paddr_t addr)
{
	if (addr > UINT32_MAX || addr & (RST_EVB_ALIGN - 1))
		return TEE_ERROR_BAD_PARAMETERS;

	io_write32(turing + TURING_Q6SS_RST_EVB, (addr >> 4) & RST_EVB_MASK);
	io_write32(turing + TURING_Q6SS_RST_EVB_SEL, RST_EVB_SEL_SECURE);
	dsb();

	DMSG("CDSP RST_EVB_SEL %#"PRIx32" RST_EVB %#"PRIx32,
	     io_read32(turing + TURING_Q6SS_RST_EVB_SEL),
	     io_read32(turing + TURING_Q6SS_RST_EVB));

	return TEE_SUCCESS;
}

static TEE_Result cdsp_fw_shutdown(struct qcom_pas_data *data)
{
	TEE_Result res = TEE_SUCCESS;

	if (!turing_needs_reset)
		return TEE_SUCCESS;

	res = qcom_clock_pas_reset(data->clk_group);
	if (!res)
		turing_needs_reset = false;

	return res;
}

/*
 * The NSP Q6 PLL and core clock are set up while the boot FSM waits at its
 * auto-break, so that the core never runs before them. The PAS core resets
 * the subsystem if this fails.
 */
static TEE_Result cdsp_fw_start(struct qcom_pas_data *data)
{
	vaddr_t turing = turing_base(data);
	TEE_Result res = TEE_SUCCESS;
	paddr_t dtb = 0;
	size_t dtb_size = 0;
	vaddr_t q6ss = 0;

	if (!turing)
		return TEE_ERROR_GENERIC;
	q6ss = turing + TURING_QDSP6SS;

	/* A failed shutdown may have left the core running */
	if (turing_needs_reset) {
		EMSG("CDSP not reset since its last start");
		return TEE_ERROR_BAD_STATE;
	}

	res = qcom_pas_get_fw(DTB_ID_TURING, &dtb, &dtb_size);
	if (res) {
		EMSG("CDSP device tree image not loaded");
		return res;
	}

	/* The PAS core enabled the clock group, so the reset is needed now */
	turing_needs_reset = true;

	res = cdsp_set_boot_addr(turing, data->fw_base);
	if (res)
		return res;

	res = q6ss_set_dtb_params(q6ss, dtb, dtb_size);
	if (res)
		return res;

	res = q6ss_boot_to_break(q6ss);
	if (!res)
		res = qcom_clock_enable_pas_processor(data->clk_group);
	if (!res)
		res = q6ss_boot_resume(q6ss);

	return res;
}

/*
 * The device tree image is data only: the CDSP start hands it over. Linux
 * starts it before every CDSP start, so the chip choice made here is in
 * place for the Turing clock group setup of that start.
 */
static TEE_Result cdsp_dtb_start(struct qcom_pas_data *data __unused)
{
	struct qcom_socinfo info = { };
	TEE_Result res = TEE_SUCCESS;

	res = qcom_socinfo_read(&info);
	if (res)
		return res;

	switch (qcom_chip_family(info.id)) {
	case CHIP_FAMILY_HAWI:
		qcom_clock_pas_set_nsp_halt_loopback(true);
		return TEE_SUCCESS;
	case CHIP_FAMILY_MAILI:
		qcom_clock_pas_set_nsp_halt_loopback(false);
		return TEE_SUCCESS;
	default:
		return TEE_ERROR_NOT_SUPPORTED;
	}
}

static TEE_Result cdsp_dtb_shutdown(struct qcom_pas_data *data __unused)
{
	return TEE_SUCCESS;
}

static TEE_Result cdsp_get_resource_table(struct resource_table *rt,
					  size_t *rt_size)
{
	const struct fw_rsc_hdr header = {
		.type = RSC_DEVMEM,
	};
	static struct resource_table table = {
		.ver = 1,
		.num = TURING_NUM_MEM_RESOURCES,
		.offset[TURING_NUM_MEM_RESOURCES - 1] = 0,
	};
	static struct resource_table maili_table = {
		.ver = 1,
		.num = MAILI_TURING_NUM_MEM_RESOURCES,
		.offset[MAILI_TURING_NUM_MEM_RESOURCES - 1] = 0,
	};
	struct qcom_socinfo info = { };
	TEE_Result res = TEE_SUCCESS;

	res = qcom_socinfo_read(&info);
	if (res)
		return res;

	switch (qcom_chip_family(info.id)) {
	case CHIP_FAMILY_HAWI:
		return get_mem_rsc(rt, rt_size, &table, &header,
				   turing_mem_res,
				   TURING_RESOURCE_TABLE_HEADER_SIZE,
				   TURING_RESOURCE_TABLE_SIZE);
	case CHIP_FAMILY_MAILI:
		return get_mem_rsc(rt, rt_size, &maili_table, &header,
				   maili_turing_mem_res,
				   MAILI_TURING_RESOURCE_TABLE_HEADER_SIZE,
				   MAILI_TURING_RESOURCE_TABLE_SIZE);
	default:
		return TEE_ERROR_NOT_SUPPORTED;
	}
}

const struct qcom_pas_ops cdsp_dtb_ops = {
	.fw_start = cdsp_dtb_start,
	.fw_shutdown = cdsp_dtb_shutdown,
};

const struct qcom_pas_ops cdsp_ops = {
	.fw_start = cdsp_fw_start,
	.fw_shutdown = cdsp_fw_shutdown,
	.get_resource_table = cdsp_get_resource_table,
};
