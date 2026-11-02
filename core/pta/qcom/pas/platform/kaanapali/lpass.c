// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/clk_qcom.h>
#include <drivers/qcom/chipinfo/chipinfo.h>
#include <io.h>
#include <resource_table.h>
#include <stdint.h>
#include <util.h>

#include "lpass.h"
#include "pas_q6ss.h"
#include "q6ss.h"

/* Relative to LPASS_BASE */
#define LPASS_QDSP6SS			0x800000
#define LPASS_ALT_RESET_Q6SS		0xeea000
#define LPASS_EFUSE_Q6SS_EVB_SEL	0xeeb000

/*
 * Peripherals the ADSP reaches through its SMMU stream, identity mapped: the
 * SM8850 "ADSP Q6 ELF" stage-2 aperture, plus SMEM, the LLCC LPI region
 * the ADSP island runs from and the PMIC arbiter channels, which the
 * aperture does not list.
 */
static const struct fw_rsc_devmem lpass_mem_res[] = {
	{ .name = "gcc_pll", .flags = IOMMU_READ,
		.da = 0x00100000, .pa = 0x00100000, .len = 0x0000c000, },
	{ .name = "gcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00110000, .pa = 0x00110000, .len = 0x00002000, },
	{ .name = "gcc1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00117000, .pa = 0x00117000, .len = 0x00002000, },
	{ .name = "gcc2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0011e000, .pa = 0x0011e000, .len = 0x00001000, },
	{ .name = "gcc3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00123000, .pa = 0x00123000, .len = 0x00001000, },
	{ .name = "gcc4", .flags = IOMMU_READ,
		.da = 0x00138000, .pa = 0x00138000, .len = 0x00001000, },
	{ .name = "gcc5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00145000, .pa = 0x00145000, .len = 0x00001000, },
	{ .name = "gcc6", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00147000, .pa = 0x00147000, .len = 0x00001000, },
	{ .name = "gcc7", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00155000, .pa = 0x00155000, .len = 0x00001000, },
	{ .name = "gcc8", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00162000, .pa = 0x00162000, .len = 0x00001000, },
	{ .name = "gcc9", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0016b000, .pa = 0x0016b000, .len = 0x00002000, },
	{ .name = "gcc10", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0016f000, .pa = 0x0016f000, .len = 0x00001000, },
	{ .name = "gcc11", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001a8000, .pa = 0x001a8000, .len = 0x00002000, },
	{ .name = "rng_cm_cm_soc_qrng_cm", .flags = IOMMU_READ,
		.da = 0x010c0000, .pa = 0x010c0000, .len = 0x00001000, },
	{ .name = "rng_ee4_ee4_soc_qrng_sub", .flags = IOMMU_READ,
		.da = 0x010c4000, .pa = 0x010c4000, .len = 0x00001000, },
	{ .name = "ipc_core", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01103000, .pa = 0x01103000, .len = 0x00001000, },
	{ .name = "ipc_core1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x011c1000, .pa = 0x011c1000, .len = 0x00001000, },
	{ .name = "ipc_core2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01281000, .pa = 0x01281000, .len = 0x00001000, },
	{ .name = "ipc_core3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01341000, .pa = 0x01341000, .len = 0x00001000, },
	{ .name = "ipc_core4", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01401000, .pa = 0x01401000, .len = 0x00001000, },
	{ .name = "pcie0_pcie_parf", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01c00000, .pa = 0x01c00000, .len = 0x00001000, },
	{ .name = "pcie_rscc_rscc_rscc_rsc", .flags = IOMMU_READ,
		.da = 0x01d00000, .pa = 0x01d00000, .len = 0x00002000, },
	{ .name = "pcie_rscc_crm_client", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01d02000, .pa = 0x01d02000, .len = 0x00001000, },
	{ .name = "pcie_rscc_crmb", .flags = IOMMU_READ,
		.da = 0x01d03000, .pa = 0x01d03000, .len = 0x00003000, },
	{ .name = "pcie_rscc_pcie_pcie_sm", .flags = IOMMU_READ,
		.da = 0x01d07000, .pa = 0x01d07000, .len = 0x00007000, },
	{ .name = "crypto0_crypto_bam", .flags = IOMMU_READ,
		.da = 0x01dc4000, .pa = 0x01dc4000, .len = 0x00001000, },
	{ .name = "crypto0_crypto_bam1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01dc5000, .pa = 0x01dc5000, .len = 0x00001000, },
	{ .name = "crypto0_crypto_bam2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01dc8000, .pa = 0x01dc8000, .len = 0x00001000, },
	{ .name = "crypto0_crypto", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01dfa000, .pa = 0x01dfa000, .len = 0x00001000, },
	{ .name = "crypto0_crypto1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01dfd000, .pa = 0x01dfd000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01f40000, .pa = 0x01f40000, .len = 0x00080000, },
	{ .name = "tcsr_tcsr_regs1", .flags = IOMMU_READ,
		.da = 0x01fc0000, .pa = 0x01fc0000, .len = 0x00010000, },
	{ .name = "tcsr_tcsr_regs2", .flags = IOMMU_READ,
		.da = 0x01fd1000, .pa = 0x01fd1000, .len = 0x00004000, },
	{ .name = "tcsr_tcsr_regs3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01fd5000, .pa = 0x01fd5000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs4", .flags = IOMMU_READ,
		.da = 0x01fd6000, .pa = 0x01fd6000, .len = 0x00013000, },
	{ .name = "tcsr_tcsr_regs5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01fe9000, .pa = 0x01fe9000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs6", .flags = IOMMU_READ,
		.da = 0x01fea000, .pa = 0x01fea000, .len = 0x00006000, },
	{ .name = "lpass_lpicx_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x07437000, .pa = 0x07437000, .len = 0x00007000, },
	{ .name = "lpass_ag_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x07f4d000, .pa = 0x07f4d000, .len = 0x00002000, },
	{ .name = "eud_mode_manager", .flags = IOMMU_READ,
		.da = 0x088e1000, .pa = 0x088e1000, .len = 0x00002000, },
	{ .name = "usb2phy_cm_dwc_usb2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x088e3000, .pa = 0x088e3000, .len = 0x00001000, },
	{ .name = "mdss", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x09800000, .pa = 0x09800000, .len = 0x000c0000, },
	{ .name = "mdss1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x09955000, .pa = 0x09955000, .len = 0x00001000, },
	{ .name = "mdss2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x09ad3000, .pa = 0x09ad3000, .len = 0x00001000, },
	{ .name = "usb3_pri_dwc_usb3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0a600000, .pa = 0x0a600000, .len = 0x00003000, },
	{ .name = "rpmh_pdc_audio_audio_pdc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0b250000, .pa = 0x0b250000, .len = 0x00010000, },
	{ .name = "rpmh_pdc_grp1_seq_grp1_s", .flags = IOMMU_READ,
		.da = 0x0b5fa000, .pa = 0x0b5fa000, .len = 0x00001000, },
	{ .name = "rpmh_bcm_bcm_status", .flags = IOMMU_READ,
		.da = 0x0bbf0000, .pa = 0x0bbf0000, .len = 0x00002000, },
	{ .name = "rpmh_cprf_cprf", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c204000, .pa = 0x0c204000, .len = 0x00002000, },
	{ .name = "aoss_peripherals", .flags = IOMMU_READ,
		.da = 0x0c210000, .pa = 0x0c210000, .len = 0x00080000, },
	{ .name = "aop_ss_msg_ram_drv4", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c340000, .pa = 0x0c340000, .len = 0x00001000, },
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
	{ .name = "aop_ss_msg_ram_drv14", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c3e0000, .pa = 0x0c3e0000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv15", .flags = IOMMU_READ,
		.da = 0x0c3f0000, .pa = 0x0c3f0000, .len = 0x00001000, },
	{ .name = "pmic_arb_core", .flags = IOMMU_READ,
		.da = 0x0c400000, .pa = 0x0c400000, .len = 0x0000b000, },
	{ .name = "spmi0_spmi_cfg_top", .flags = IOMMU_READ,
		.da = 0x0c425000, .pa = 0x0c425000, .len = 0x0000d000, },
	{ .name = "spmi1_spmi_cfg_top", .flags = IOMMU_READ,
		.da = 0x0c436000, .pa = 0x0c436000, .len = 0x0000d000, },
	{ .name = "pmic_arb_core_registers_", .flags = IOMMU_READ,
		.da = 0x0c4c0000, .pa = 0x0c4c0000, .len = 0x000c0000, },
	{ .name = "pmic_arb_core_registers1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c580000, .pa = 0x0c580000, .len = 0x00040000, },
	{ .name = "pmic_arb_core_registers2", .flags = IOMMU_READ,
		.da = 0x0c5c0000, .pa = 0x0c5c0000, .len = 0x00320000, },
	{ .name = "pmic_arb_chnls", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c900000, .pa = 0x0c900000, .len = 0x00400000, },
	{ .name = "tlmm", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0f000000, .pa = 0x0f000000, .len = 0x01000000, },
	{ .name = "qdss_csr", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10001000, .pa = 0x10001000, .len = 0x00002000, },
	{ .name = "qdss_in_fun0_in_fun0_cxa", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10041000, .pa = 0x10041000, .len = 0x00001000, },
	{ .name = "qdss_repl64_repl64_cxatb", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10046000, .pa = 0x10046000, .len = 0x00001000, },
	{ .name = "qdss_etr1_etr1_cxtmc_r64", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x1004f000, .pa = 0x1004f000, .len = 0x00001000, },
	{ .name = "qdss_aoss_apb_fun0_fun0_", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x11304000, .pa = 0x11304000, .len = 0x00002000, },
	{ .name = "qdss_aoss_apb_swaocsr_sw", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x11311000, .pa = 0x11311000, .len = 0x00001000, },
	{ .name = "qdss_ddrss_lpi_ddrss_lpi", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x11330000, .pa = 0x11330000, .len = 0x00006000, },
	{ .name = "qdss_lpass_lpi_lpass_lpi", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x11340000, .pa = 0x11340000, .len = 0x00020000, },
	{ .name = "system_imem", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x14680000, .pa = 0x14680000, .len = 0x00001000, },
	{ .name = "qdss_stm", .flags = IOMMU_WRITE,
		.da = 0x16000000, .pa = 0x16000000, .len = 0x01000000, },
	{ .name = "tme_cpulayer_csr", .flags = IOMMU_READ,
		.da = 0x20c02000, .pa = 0x20c02000, .len = 0x00001000, },
	{ .name = "qfprom_corr", .flags = IOMMU_READ,
		.da = 0x221c2000, .pa = 0x221c2000, .len = 0x00002000, },
	{ .name = "fuse_controller_sw_range", .flags = IOMMU_READ,
		.da = 0x221c8000, .pa = 0x221c8000, .len = 0x00001000, },
	{ .name = "shrm2_rvss_periph_shrm2_", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31078000, .pa = 0x31078000, .len = 0x00001000, },
	{ .name = "ddr_reg_ddr_ss_regs", .flags = IOMMU_READ,
		.da = 0x31080000, .pa = 0x31080000, .len = 0x00001000, },
	{ .name = "dpcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x310a0000, .pa = 0x310a0000, .len = 0x00008000, },
	{ .name = "lpicc_lpicc_reg", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31321000, .pa = 0x31321000, .len = 0x00001000, },
	{ .name = "mach9_0_llcc_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31803000, .pa = 0x31803000, .len = 0x00001000, },
	{ .name = "mach9_0_llcc_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3180c000, .pa = 0x3180c000, .len = 0x00001000, },
	{ .name = "mach9_0_llcc_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31816000, .pa = 0x31816000, .len = 0x00001000, },
	{ .name = "mach9_0_llcc_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31823000, .pa = 0x31823000, .len = 0x00001000, },
	{ .name = "mach9_0_llcc_trp4", .flags = IOMMU_READ,
		.da = 0x31841000, .pa = 0x31841000, .len = 0x00001000, },
	{ .name = "mach9_0_llcc_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31849000, .pa = 0x31849000, .len = 0x00001000, },
	{ .name = "mach9_0_llcc_common", .flags = IOMMU_READ,
		.da = 0x31864000, .pa = 0x31864000, .len = 0x00001000, },
	{ .name = "mach9_2_llcc_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c03000, .pa = 0x31c03000, .len = 0x00001000, },
	{ .name = "mach9_2_llcc_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c0c000, .pa = 0x31c0c000, .len = 0x00001000, },
	{ .name = "mach9_2_llcc_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c16000, .pa = 0x31c16000, .len = 0x00001000, },
	{ .name = "mach9_2_llcc_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c23000, .pa = 0x31c23000, .len = 0x00001000, },
	{ .name = "mach9_2_llcc_trp4", .flags = IOMMU_READ,
		.da = 0x31c41000, .pa = 0x31c41000, .len = 0x00001000, },
	{ .name = "mach9_2_llcc_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c49000, .pa = 0x31c49000, .len = 0x00001000, },
	{ .name = "mach9_1_llcc_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32803000, .pa = 0x32803000, .len = 0x00001000, },
	{ .name = "mach9_1_llcc_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3280c000, .pa = 0x3280c000, .len = 0x00001000, },
	{ .name = "mach9_1_llcc_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32816000, .pa = 0x32816000, .len = 0x00001000, },
	{ .name = "mach9_1_llcc_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32823000, .pa = 0x32823000, .len = 0x00001000, },
	{ .name = "mach9_1_llcc_trp4", .flags = IOMMU_READ,
		.da = 0x32841000, .pa = 0x32841000, .len = 0x00001000, },
	{ .name = "mach9_1_llcc_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32849000, .pa = 0x32849000, .len = 0x00001000, },
	{ .name = "mach9_3_llcc_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c03000, .pa = 0x32c03000, .len = 0x00001000, },
	{ .name = "mach9_3_llcc_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c0c000, .pa = 0x32c0c000, .len = 0x00001000, },
	{ .name = "mach9_3_llcc_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c16000, .pa = 0x32c16000, .len = 0x00001000, },
	{ .name = "mach9_3_llcc_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c23000, .pa = 0x32c23000, .len = 0x00001000, },
	{ .name = "mach9_3_llcc_trp4", .flags = IOMMU_READ,
		.da = 0x32c41000, .pa = 0x32c41000, .len = 0x00001000, },
	{ .name = "mach9_3_llcc_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c49000, .pa = 0x32c49000, .len = 0x00001000, },
	{ .name = "llcc_or_bcast_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34803000, .pa = 0x34803000, .len = 0x00001000, },
	{ .name = "llcc_or_bcast_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3480c000, .pa = 0x3480c000, .len = 0x00001000, },
	{ .name = "llcc_or_bcast_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34816000, .pa = 0x34816000, .len = 0x00001000, },
	{ .name = "llcc_or_bcast_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34823000, .pa = 0x34823000, .len = 0x00001000, },
	{ .name = "llcc_or_bcast_trp4", .flags = IOMMU_READ,
		.da = 0x34841000, .pa = 0x34841000, .len = 0x00001000, },
	{ .name = "llcc_or_bcast_trp5", .flags = IOMMU_READ,
		.da = 0x34845000, .pa = 0x34845000, .len = 0x00001000, },
	{ .name = "llcc_or_bcast_trp6", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34849000, .pa = 0x34849000, .len = 0x00001000, },
	{ .name = "llcc_or_bcast_lcp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34906000, .pa = 0x34906000, .len = 0x00002000, },
	{ .name = "llcc_and_bcast_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c03000, .pa = 0x34c03000, .len = 0x00001000, },
	{ .name = "llcc_and_bcast_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c0c000, .pa = 0x34c0c000, .len = 0x00001000, },
	{ .name = "llcc_and_bcast_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c16000, .pa = 0x34c16000, .len = 0x00001000, },
	{ .name = "llcc_and_bcast_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c23000, .pa = 0x34c23000, .len = 0x00001000, },
	{ .name = "llcc_and_bcast_trp4", .flags = IOMMU_READ,
		.da = 0x34c41000, .pa = 0x34c41000, .len = 0x00001000, },
	{ .name = "llcc_and_bcast_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c49000, .pa = 0x34c49000, .len = 0x00001000, },
	{ .name = "llcc_and_bcast_common", .flags = IOMMU_READ,
		.da = 0x34c64000, .pa = 0x34c64000, .len = 0x00001000, },
	{ .name = "llcc_and_bcast_lcp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34d06000, .pa = 0x34d06000, .len = 0x00002000, },
	{ .name = "pcie_gen4x2_space_0", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x40000000, .pa = 0x40000000, .len = 0x00001000, },
	{ .name = "pcie_gen4x2_space_01", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x40002000, .pa = 0x40002000, .len = 0x23ffe000, },
	{ .name = "cmd_db", .flags = IOMMU_READ,
		.da = 0x81c60000, .pa = 0x81c60000, .len = 0x00020000, },
	{ .name = "smem", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x81d00000, .pa = 0x81d00000, .len = 0x00200000, },
	{ .name = "adsp_mhi", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x82380000, .pa = 0x82380000, .len = 0x00020000, },
	{ .name = "llcc_lpi", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0xff800000, .pa = 0xff800000, .len = 0x00800000, },
};

/* Clocks set up or core started, and the subsystem not reset since */
static bool lpass_needs_reset;

static vaddr_t lpass_base(struct qcom_pas_data *data)
{
	return io_pa_or_va(&data->base, data->size);
}

static TEE_Result lpass_fw_shutdown(struct qcom_pas_data *data)
{
	TEE_Result res = qcom_clock_pas_reset(data->clk_group);

	if (!res)
		lpass_needs_reset = false;

	return res;
}

static TEE_Result lpass_dtb_start(struct qcom_pas_data *data)
{
	vaddr_t base = lpass_base(data);

	if (!base)
		return TEE_ERROR_GENERIC;

	lpass_needs_reset = true;

	return pas_q6ss_set_dtb_params(base + LPASS_QDSP6SS, data->fw_base,
				       data->fw_size,
				       CHIPINFO_FAMILY_KAANAPALI);
}

/* The PAS core resets the subsystem if this fails */
static TEE_Result lpass_fw_start(struct qcom_pas_data *data)
{
	vaddr_t base = lpass_base(data);

	if (!base)
		return TEE_ERROR_GENERIC;

	/* Boot from RST_EVB, not from the fused EVB, out of alternate reset */
	q6ss_set_boot_addr(base + LPASS_QDSP6SS, data->fw_base);
	io_clrbits32(base + LPASS_EFUSE_Q6SS_EVB_SEL, BIT(0));
	io_clrbits32(base + LPASS_ALT_RESET_Q6SS, BIT(0));
	dsb();

	return q6ss_boot(base + LPASS_QDSP6SS);
}

/*
 * The core runs this only once the image is down (depends_on). The image
 * shutdown and a failed start reset the subsystem; reset here only if
 * none did since the DTB stage.
 */
static TEE_Result lpass_dtb_shutdown(struct qcom_pas_data *data)
{
	if (!lpass_needs_reset)
		return TEE_SUCCESS;

	return lpass_fw_shutdown(data);
}

const struct qcom_pas_ops lpass_dtb_ops = {
	.fw_start = lpass_dtb_start,
	.fw_shutdown = lpass_dtb_shutdown,
};

const struct qcom_pas_ops lpass_ops = {
	.fw_start = lpass_fw_start,
	.fw_shutdown = lpass_fw_shutdown,
	.devmem = lpass_mem_res,
	.devmem_num = ARRAY_SIZE(lpass_mem_res),
};
