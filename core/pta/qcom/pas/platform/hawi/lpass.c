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

#include "lpass.h"
#include "q6ss.h"
#include "socinfo.h"

/* Relative to LPASS_BASE */
#define LPASS_QDSP6SS			0x1000000
#define LPASS_ALT_RESET_Q6SS		0x15ea000
#define LPASS_EFUSE_Q6SS_EVB_SEL	0x15eb000
#define LPASS_EFUSE_Q6SS_EVB_ADDR	0x15eb004

#define ALT_RESET_Q6SS_ARES		BIT(0)
#define EVB_SEL_SECURE			BIT(0)
/* EVB_ADDR holds bits 31:8 of the boot address in bits 27:4 */
#define EVB_ADDR_MASK			GENMASK_32(27, 4)
#define EVB_ADDR_ALIGN			0x100

/*
 * Peripherals the ADSP firmware accesses through its SMMU stream, identity
 * mapped, including the global sync memory, plus SMEM less the page the
 * ADSP has no access to and the LLCC LPI region.
 */
static const struct fw_rsc_devmem lpass_mem_res[] = {
	{ .name = "gcc_pll", .flags = IOMMU_READ,
		.da = 0x00100000, .pa = 0x00100000, .len = 0x0000d000, },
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
		.da = 0x00167000, .pa = 0x00167000, .len = 0x00002000, },
	{ .name = "gcc10", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0016b000, .pa = 0x0016b000, .len = 0x00002000, },
	{ .name = "gcc11", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0016f000, .pa = 0x0016f000, .len = 0x00001000, },
	{ .name = "gcc12", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0018e000, .pa = 0x0018e000, .len = 0x00001000, },
	{ .name = "gcc13", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001a8000, .pa = 0x001a8000, .len = 0x00002000, },
	{ .name = "eud_mode_manager", .flags = IOMMU_READ,
		.da = 0x00fe1000, .pa = 0x00fe1000, .len = 0x00002000, },
	{ .name = "usb2phy_cm_dwc_usb2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00fe3000, .pa = 0x00fe3000, .len = 0x00001000, },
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
		.da = 0x01d24000, .pa = 0x01d24000, .len = 0x00001000, },
	{ .name = "crypto0_crypto_bam1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01d25000, .pa = 0x01d25000, .len = 0x00001000, },
	{ .name = "crypto0_crypto_bam2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01d28000, .pa = 0x01d28000, .len = 0x00001000, },
	{ .name = "crypto0_crypto", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01d5a000, .pa = 0x01d5a000, .len = 0x00001000, },
	{ .name = "crypto0_crypto1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01d5d000, .pa = 0x01d5d000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03a20000, .pa = 0x03a20000, .len = 0x00090000, },
	{ .name = "tcsr_tcsr_regs1", .flags = IOMMU_READ,
		.da = 0x03ab1000, .pa = 0x03ab1000, .len = 0x00004000, },
	{ .name = "tcsr_tcsr_regs2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ab5000, .pa = 0x03ab5000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs3", .flags = IOMMU_READ,
		.da = 0x03ab6000, .pa = 0x03ab6000, .len = 0x00013000, },
	{ .name = "tcsr_tcsr_regs4", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ac9000, .pa = 0x03ac9000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs5", .flags = IOMMU_READ,
		.da = 0x03aca000, .pa = 0x03aca000, .len = 0x00006000, },
	{ .name = "tcsr_tcsr_regs6", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ad1000, .pa = 0x03ad1000, .len = 0x00002000, },
	{ .name = "tcsr_tcsr_regs7", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ad6000, .pa = 0x03ad6000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs8", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03adc000, .pa = 0x03adc000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs9", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ae0000, .pa = 0x03ae0000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs10", .flags = IOMMU_READ,
		.da = 0x03b0d000, .pa = 0x03b0d000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs11", .flags = IOMMU_READ,
		.da = 0x03b11000, .pa = 0x03b11000, .len = 0x00001000, },
	{ .name = "lpass_lpi_tcm", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x068fc000, .pa = 0x068fc000, .len = 0x00002000, },
	{ .name = "lpass_lpicx_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x07c37000, .pa = 0x07c37000, .len = 0x00007000, },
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
		.da = 0x0c304000, .pa = 0x0c304000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv7", .flags = IOMMU_READ,
		.da = 0x0c307000, .pa = 0x0c307000, .len = 0x00007000, },
	{ .name = "aop_ss_msg_ram_drv14", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c30e000, .pa = 0x0c30e000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv15", .flags = IOMMU_READ,
		.da = 0x0c30f000, .pa = 0x0c30f000, .len = 0x00001000, },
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
		.da = 0x11340000, .pa = 0x11340000, .len = 0x00022000, },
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
		.da = 0x31058000, .pa = 0x31058000, .len = 0x00001000, },
	{ .name = "ddr_reg_ddr_ss_regs", .flags = IOMMU_READ,
		.da = 0x310bc000, .pa = 0x310bc000, .len = 0x00001000, },
	{ .name = "lpicc_lpicc_reg", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31301000, .pa = 0x31301000, .len = 0x00001000, },
	{ .name = "machx_0_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31803000, .pa = 0x31803000, .len = 0x00001000, },
	{ .name = "machx_0_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3180c000, .pa = 0x3180c000, .len = 0x00001000, },
	{ .name = "machx_0_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31823000, .pa = 0x31823000, .len = 0x00001000, },
	{ .name = "machx_0_trp3", .flags = IOMMU_READ,
		.da = 0x31841000, .pa = 0x31841000, .len = 0x00001000, },
	{ .name = "machx_0_common", .flags = IOMMU_READ,
		.da = 0x31864000, .pa = 0x31864000, .len = 0x00001000, },
	{ .name = "machx_2_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c03000, .pa = 0x31c03000, .len = 0x00001000, },
	{ .name = "machx_2_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c0c000, .pa = 0x31c0c000, .len = 0x00001000, },
	{ .name = "machx_2_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c23000, .pa = 0x31c23000, .len = 0x00001000, },
	{ .name = "machx_2_trp3", .flags = IOMMU_READ,
		.da = 0x31c41000, .pa = 0x31c41000, .len = 0x00001000, },
	{ .name = "machx_1_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32803000, .pa = 0x32803000, .len = 0x00001000, },
	{ .name = "machx_1_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3280c000, .pa = 0x3280c000, .len = 0x00001000, },
	{ .name = "machx_1_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32823000, .pa = 0x32823000, .len = 0x00001000, },
	{ .name = "machx_1_trp3", .flags = IOMMU_READ,
		.da = 0x32841000, .pa = 0x32841000, .len = 0x00001000, },
	{ .name = "machx_3_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c03000, .pa = 0x32c03000, .len = 0x00001000, },
	{ .name = "machx_3_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c0c000, .pa = 0x32c0c000, .len = 0x00001000, },
	{ .name = "machx_3_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c23000, .pa = 0x32c23000, .len = 0x00001000, },
	{ .name = "machx_3_trp3", .flags = IOMMU_READ,
		.da = 0x32c41000, .pa = 0x32c41000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34803000, .pa = 0x34803000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3480c000, .pa = 0x3480c000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34823000, .pa = 0x34823000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp3", .flags = IOMMU_READ,
		.da = 0x34845000, .pa = 0x34845000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp4", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34849000, .pa = 0x34849000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_lcp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34906000, .pa = 0x34906000, .len = 0x00002000, },
	{ .name = "machx_and_bcast_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c03000, .pa = 0x34c03000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_llcc1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c0c000, .pa = 0x34c0c000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_llcc2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c23000, .pa = 0x34c23000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_llcc3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c49000, .pa = 0x34c49000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_llcc4", .flags = IOMMU_READ,
		.da = 0x34ca4000, .pa = 0x34ca4000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_llcc5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34d06000, .pa = 0x34d06000, .len = 0x00002000, },
	{ .name = "pcie_gen3x2_space_0", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x40000000, .pa = 0x40000000, .len = 0x24000000, },
	{ .name = "cmd_db", .flags = IOMMU_READ,
		.da = 0x81c60000, .pa = 0x81c60000, .len = 0x00020000, },
	{ .name = "adsp_mhi", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x82380000, .pa = 0x82380000, .len = 0x00020000, },
	{ .name = "smem", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x82700000, .pa = 0x82700000, .len = 0x00284000, },
	{ .name = "smem1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x82985000, .pa = 0x82985000, .len = 0x0017b000, },
	{ .name = "global_sync", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0xd7a00000, .pa = 0xd7a00000, .len = 0x00200000, },
	{ .name = "llcc_lpi", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0xff800000, .pa = 0xff800000, .len = 0x00800000, },
};

DEFINE_RESOURCE_TABLE(LPASS, ARRAY_SIZE(lpass_mem_res));

/*
 * The same for the SM8950, from its own "ADSP Q6 ELF" stage-2 aperture,
 * plus SMEM less the page the ADSP has no access to and its LLCC LPI
 * region.
 */
static const struct fw_rsc_devmem maili_lpass_mem_res[] = {
	{ .name = "gcc_pll", .flags = IOMMU_READ,
		.da = 0x00100000, .pa = 0x00100000, .len = 0x0000d000, },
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
		.da = 0x00143000, .pa = 0x00143000, .len = 0x00001000, },
	{ .name = "gcc6", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00145000, .pa = 0x00145000, .len = 0x00001000, },
	{ .name = "gcc7", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00147000, .pa = 0x00147000, .len = 0x00001000, },
	{ .name = "gcc8", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00155000, .pa = 0x00155000, .len = 0x00001000, },
	{ .name = "gcc9", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00162000, .pa = 0x00162000, .len = 0x00001000, },
	{ .name = "gcc10", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00167000, .pa = 0x00167000, .len = 0x00002000, },
	{ .name = "gcc11", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0016b000, .pa = 0x0016b000, .len = 0x00002000, },
	{ .name = "gcc12", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0016f000, .pa = 0x0016f000, .len = 0x00001000, },
	{ .name = "gcc13", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0018e000, .pa = 0x0018e000, .len = 0x00001000, },
	{ .name = "gcc14", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001a8000, .pa = 0x001a8000, .len = 0x00002000, },
	{ .name = "gcc15", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001ad000, .pa = 0x001ad000, .len = 0x00001000, },
	{ .name = "eud_mode_manager", .flags = IOMMU_READ,
		.da = 0x00fe1000, .pa = 0x00fe1000, .len = 0x00002000, },
	{ .name = "usb2phy_cm_dwc_usb2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00fe3000, .pa = 0x00fe3000, .len = 0x00001000, },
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
	{ .name = "pcie1_pcie_parf", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01c18000, .pa = 0x01c18000, .len = 0x00003000, },
	{ .name = "pcie_rscc_rscc_rscc_rsc", .flags = IOMMU_READ,
		.da = 0x01d00000, .pa = 0x01d00000, .len = 0x00002000, },
	{ .name = "pcie_rscc_crm_client", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01d02000, .pa = 0x01d02000, .len = 0x00001000, },
	{ .name = "pcie_rscc_crmb", .flags = IOMMU_READ,
		.da = 0x01d03000, .pa = 0x01d03000, .len = 0x00003000, },
	{ .name = "pcie_rscc_pcie_pcie_sm", .flags = IOMMU_READ,
		.da = 0x01d07000, .pa = 0x01d07000, .len = 0x00007000, },
	{ .name = "crypto0_crypto_bam", .flags = IOMMU_READ,
		.da = 0x01d24000, .pa = 0x01d24000, .len = 0x00001000, },
	{ .name = "crypto0_crypto_bam1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01d25000, .pa = 0x01d25000, .len = 0x00001000, },
	{ .name = "crypto0_crypto_bam2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01d28000, .pa = 0x01d28000, .len = 0x00001000, },
	{ .name = "crypto0_crypto", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01d5a000, .pa = 0x01d5a000, .len = 0x00001000, },
	{ .name = "crypto0_crypto1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01d5d000, .pa = 0x01d5d000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03a20000, .pa = 0x03a20000, .len = 0x00090000, },
	{ .name = "tcsr_tcsr_regs1", .flags = IOMMU_READ,
		.da = 0x03ab1000, .pa = 0x03ab1000, .len = 0x00004000, },
	{ .name = "tcsr_tcsr_regs2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ab5000, .pa = 0x03ab5000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs3", .flags = IOMMU_READ,
		.da = 0x03ab6000, .pa = 0x03ab6000, .len = 0x00013000, },
	{ .name = "tcsr_tcsr_regs4", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ac9000, .pa = 0x03ac9000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs5", .flags = IOMMU_READ,
		.da = 0x03aca000, .pa = 0x03aca000, .len = 0x00006000, },
	{ .name = "tcsr_tcsr_regs6", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ad1000, .pa = 0x03ad1000, .len = 0x00002000, },
	{ .name = "tcsr_tcsr_regs7", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ad6000, .pa = 0x03ad6000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs8", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03adc000, .pa = 0x03adc000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs9", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03ae0000, .pa = 0x03ae0000, .len = 0x00003000, },
	{ .name = "tcsr_tcsr_regs10", .flags = IOMMU_READ,
		.da = 0x03b0d000, .pa = 0x03b0d000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs11", .flags = IOMMU_READ,
		.da = 0x03b11000, .pa = 0x03b11000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs12", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x03b13000, .pa = 0x03b13000, .len = 0x00001000, },
	{ .name = "lpass_lpi_tcm", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x067fc000, .pa = 0x067fc000, .len = 0x00002000, },
	{ .name = "lpass_lpicx_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x07c37000, .pa = 0x07c37000, .len = 0x00007000, },
	{ .name = "lpass_audio_lpm", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x08ef8000, .pa = 0x08ef8000, .len = 0x00002000, },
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
		.da = 0x0c304000, .pa = 0x0c304000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv7", .flags = IOMMU_READ,
		.da = 0x0c307000, .pa = 0x0c307000, .len = 0x00007000, },
	{ .name = "aop_ss_msg_ram_drv14", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c30e000, .pa = 0x0c30e000, .len = 0x00001000, },
	{ .name = "aop_ss_msg_ram_drv15", .flags = IOMMU_READ,
		.da = 0x0c30f000, .pa = 0x0c30f000, .len = 0x00001000, },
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
		.da = 0x11340000, .pa = 0x11340000, .len = 0x00022000, },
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
	{ .name = "ddr_reg_ddr_ss_regs", .flags = IOMMU_READ,
		.da = 0x310bc000, .pa = 0x310bc000, .len = 0x00001000, },
	{ .name = "lpicc_lpicc_reg", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31301000, .pa = 0x31301000, .len = 0x00001000, },
	{ .name = "machx_0_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31803000, .pa = 0x31803000, .len = 0x00001000, },
	{ .name = "machx_0_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3180c000, .pa = 0x3180c000, .len = 0x00001000, },
	{ .name = "machx_0_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31823000, .pa = 0x31823000, .len = 0x00001000, },
	{ .name = "machx_0_trp3", .flags = IOMMU_READ,
		.da = 0x31841000, .pa = 0x31841000, .len = 0x00001000, },
	{ .name = "machx_0_common", .flags = IOMMU_READ,
		.da = 0x31864000, .pa = 0x31864000, .len = 0x00001000, },
	{ .name = "machx_2_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c03000, .pa = 0x31c03000, .len = 0x00001000, },
	{ .name = "machx_2_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c0c000, .pa = 0x31c0c000, .len = 0x00001000, },
	{ .name = "machx_2_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x31c23000, .pa = 0x31c23000, .len = 0x00001000, },
	{ .name = "machx_2_trp3", .flags = IOMMU_READ,
		.da = 0x31c41000, .pa = 0x31c41000, .len = 0x00001000, },
	{ .name = "machx_1_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32803000, .pa = 0x32803000, .len = 0x00001000, },
	{ .name = "machx_1_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3280c000, .pa = 0x3280c000, .len = 0x00001000, },
	{ .name = "machx_1_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32823000, .pa = 0x32823000, .len = 0x00001000, },
	{ .name = "machx_1_trp3", .flags = IOMMU_READ,
		.da = 0x32841000, .pa = 0x32841000, .len = 0x00001000, },
	{ .name = "machx_3_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c03000, .pa = 0x32c03000, .len = 0x00001000, },
	{ .name = "machx_3_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c0c000, .pa = 0x32c0c000, .len = 0x00001000, },
	{ .name = "machx_3_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x32c23000, .pa = 0x32c23000, .len = 0x00001000, },
	{ .name = "machx_3_trp3", .flags = IOMMU_READ,
		.da = 0x32c41000, .pa = 0x32c41000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34803000, .pa = 0x34803000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp1", .flags = IOMMU_READ,
		.da = 0x34805000, .pa = 0x34805000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x3480c000, .pa = 0x3480c000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34823000, .pa = 0x34823000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp4", .flags = IOMMU_READ,
		.da = 0x34845000, .pa = 0x34845000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34849000, .pa = 0x34849000, .len = 0x00001000, },
	{ .name = "machx_or_bcast_lcp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34906000, .pa = 0x34906000, .len = 0x00002000, },
	{ .name = "machx_and_bcast_llcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c03000, .pa = 0x34c03000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_llcc1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c0c000, .pa = 0x34c0c000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_llcc2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c23000, .pa = 0x34c23000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_llcc3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34c49000, .pa = 0x34c49000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_llcc4", .flags = IOMMU_READ,
		.da = 0x34ca4000, .pa = 0x34ca4000, .len = 0x00001000, },
	{ .name = "machx_and_bcast_llcc5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x34d06000, .pa = 0x34d06000, .len = 0x00002000, },
	{ .name = "pcie_gen3x2_space_0", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x40000000, .pa = 0x40000000, .len = 0x40000000, },
	{ .name = "cmd_db", .flags = IOMMU_READ,
		.da = 0x81c60000, .pa = 0x81c60000, .len = 0x00020000, },
	{ .name = "adsp_mhi", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x82380000, .pa = 0x82380000, .len = 0x00040000, },
	{ .name = "smem", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x82700000, .pa = 0x82700000, .len = 0x00284000, },
	{ .name = "smem1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x82985000, .pa = 0x82985000, .len = 0x0017b000, },
	{ .name = "llcc_lpi", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0xff800000, .pa = 0xff800000, .len = 0x00600000, },
};

DEFINE_RESOURCE_TABLE(MAILI_LPASS, ARRAY_SIZE(maili_lpass_mem_res));

/* Clocks set up or core started, and the subsystem not reset since */
static bool lpass_needs_reset;

static vaddr_t lpass_base(struct qcom_pas_data *data)
{
	return io_pa_or_va(&data->base, data->size);
}

/*
 * Boot from @addr through the secure boot address, not the fused one, with
 * the Q6 out of its alternate reset.
 */
static TEE_Result adsp_set_boot_addr(vaddr_t lpass, paddr_t addr)
{
	if (addr > UINT32_MAX || addr & (EVB_ADDR_ALIGN - 1))
		return TEE_ERROR_BAD_PARAMETERS;

	io_write32(lpass + LPASS_EFUSE_Q6SS_EVB_ADDR,
		   (addr >> 4) & EVB_ADDR_MASK);
	io_write32(lpass + LPASS_EFUSE_Q6SS_EVB_SEL, EVB_SEL_SECURE);
	io_clrbits32(lpass + LPASS_ALT_RESET_Q6SS, ALT_RESET_Q6SS_ARES);
	dsb();

	DMSG("ADSP EVB_SEL %#"PRIx32" EVB_ADDR %#"PRIx32,
	     io_read32(lpass + LPASS_EFUSE_Q6SS_EVB_SEL),
	     io_read32(lpass + LPASS_EFUSE_Q6SS_EVB_ADDR));

	return TEE_SUCCESS;
}

static TEE_Result adsp_fw_shutdown(struct qcom_pas_data *data)
{
	TEE_Result res = TEE_SUCCESS;

	if (!lpass_needs_reset)
		return TEE_SUCCESS;

	res = qcom_clock_pas_reset(data->clk_group);
	if (!res)
		lpass_needs_reset = false;

	return res;
}

/*
 * The ADSP Q6 PLL and core clock are set up while the boot FSM waits at its
 * auto-break, so that the core never runs before them. The PAS core resets
 * the subsystem if this fails.
 */
static TEE_Result adsp_fw_start(struct qcom_pas_data *data)
{
	vaddr_t lpass = lpass_base(data);
	TEE_Result res = TEE_SUCCESS;
	paddr_t dtb = 0;
	size_t dtb_size = 0;
	vaddr_t q6ss = 0;

	if (!lpass)
		return TEE_ERROR_GENERIC;
	q6ss = lpass + LPASS_QDSP6SS;

	/* A failed shutdown may have left the core running */
	if (lpass_needs_reset) {
		EMSG("ADSP not reset since its last start");
		return TEE_ERROR_BAD_STATE;
	}

	res = qcom_pas_get_fw(DTB_ID_QDSP6, &dtb, &dtb_size);
	if (res) {
		EMSG("ADSP device tree image not loaded");
		return res;
	}

	/* The PAS core enabled the clock group, so the reset is needed now */
	lpass_needs_reset = true;

	res = adsp_set_boot_addr(lpass, data->fw_base);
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

/* The chip family, with the LPI TCM banks its LPASS has */
static TEE_Result adsp_chip_family(uint32_t *family)
{
	struct qcom_socinfo info = { };
	TEE_Result res = TEE_SUCCESS;

	res = qcom_socinfo_read(&info);
	if (res)
		return res;

	*family = qcom_chip_family(info.id);
	switch (*family) {
	case CHIP_FAMILY_HAWI:
		qcom_clock_pas_set_lpi_tcm_banks(12);
		return TEE_SUCCESS;
	case CHIP_FAMILY_MAILI:
		qcom_clock_pas_set_lpi_tcm_banks(8);
		return TEE_SUCCESS;
	default:
		return TEE_ERROR_NOT_SUPPORTED;
	}
}

/* The device tree image is data only: the ADSP start hands it over */
static TEE_Result adsp_dtb_start(struct qcom_pas_data *data __unused)
{
	uint32_t family = 0;

	return adsp_chip_family(&family);
}

static TEE_Result adsp_dtb_shutdown(struct qcom_pas_data *data __unused)
{
	return TEE_SUCCESS;
}

static TEE_Result adsp_get_resource_table(struct resource_table *rt,
					  size_t *rt_size)
{
	const struct fw_rsc_hdr header = {
		.type = RSC_DEVMEM,
	};
	static struct resource_table table = {
		.ver = 1,
		.num = LPASS_NUM_MEM_RESOURCES,
		.offset[LPASS_NUM_MEM_RESOURCES - 1] = 0,
	};
	static struct resource_table maili_table = {
		.ver = 1,
		.num = MAILI_LPASS_NUM_MEM_RESOURCES,
		.offset[MAILI_LPASS_NUM_MEM_RESOURCES - 1] = 0,
	};
	uint32_t family = 0;
	TEE_Result res = TEE_SUCCESS;

	res = adsp_chip_family(&family);
	if (res)
		return res;

	if (family == CHIP_FAMILY_MAILI)
		return get_mem_rsc(rt, rt_size, &maili_table, &header,
				   maili_lpass_mem_res,
				   MAILI_LPASS_RESOURCE_TABLE_HEADER_SIZE,
				   MAILI_LPASS_RESOURCE_TABLE_SIZE);

	return get_mem_rsc(rt, rt_size, &table, &header, lpass_mem_res,
			   LPASS_RESOURCE_TABLE_HEADER_SIZE,
			   LPASS_RESOURCE_TABLE_SIZE);
}

const struct qcom_pas_ops adsp_dtb_ops = {
	.fw_start = adsp_dtb_start,
	.fw_shutdown = adsp_dtb_shutdown,
};

const struct qcom_pas_ops adsp_ops = {
	.fw_start = adsp_fw_start,
	.fw_shutdown = adsp_fw_shutdown,
	.get_resource_table = adsp_get_resource_table,
};
