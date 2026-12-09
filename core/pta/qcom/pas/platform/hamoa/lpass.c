// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/clk_qcom.h>
#include <io.h>
#include <resource_table.h>
#include <stdint.h>
#include <util.h>

#include "lpass.h"
#include "q6ss.h"

/* Relative to LPASS_BASE */
#define LPASS_EFUSE_Q6SS_EVB_SEL	0x125b000
#define LPASS_ALT_RESET_Q6SS		0x125b008

/*
 * Peripherals the ADSP reaches through its SMMU stream, identity mapped: the
 * X1E80100 "ADSP Q6 ELF" stage-2 aperture, plus the LLCC LPI region the
 * ADSP island (uImage) runs from, SMEM, and the PMIC arbiter channels the
 * ADSP firmware uses but the aperture does not list.
 */
static const struct fw_rsc_devmem lpass_mem_res[] = {
	{ .name = "gcc_pll", .flags = IOMMU_READ,
		.da = 0x00100000, .pa = 0x00100000, .len = 0x0000c000, },
	{ .name = "gcc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00110000, .pa = 0x00110000, .len = 0x00001000, },
	{ .name = "gcc1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00113000, .pa = 0x00113000, .len = 0x00001000, },
	{ .name = "gcc2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00118000, .pa = 0x00118000, .len = 0x00001000, },
	{ .name = "gcc3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0011e000, .pa = 0x0011e000, .len = 0x00001000, },
	{ .name = "gcc4", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00123000, .pa = 0x00123000, .len = 0x00001000, },
	{ .name = "gcc5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0012c000, .pa = 0x0012c000, .len = 0x00001000, },
	{ .name = "gcc6", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0012f000, .pa = 0x0012f000, .len = 0x00003000, },
	{ .name = "gcc7", .flags = IOMMU_READ,
		.da = 0x00138000, .pa = 0x00138000, .len = 0x00001000, },
	{ .name = "gcc8", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0013e000, .pa = 0x0013e000, .len = 0x00001000, },
	{ .name = "gcc9", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00142000, .pa = 0x00142000, .len = 0x00001000, },
	{ .name = "gcc10", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00147000, .pa = 0x00147000, .len = 0x00001000, },
	{ .name = "gcc11", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00155000, .pa = 0x00155000, .len = 0x00001000, },
	{ .name = "gcc12", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00158000, .pa = 0x00158000, .len = 0x00001000, },
	{ .name = "gcc13", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00162000, .pa = 0x00162000, .len = 0x00001000, },
	{ .name = "gcc14", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0016b000, .pa = 0x0016b000, .len = 0x00002000, },
	{ .name = "gcc15", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0016f000, .pa = 0x0016f000, .len = 0x00001000, },
	{ .name = "gcc16", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0018d000, .pa = 0x0018d000, .len = 0x00002000, },
	{ .name = "gcc17", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001a0000, .pa = 0x001a0000, .len = 0x00001000, },
	{ .name = "gcc18", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001a5000, .pa = 0x001a5000, .len = 0x00001000, },
	{ .name = "gcc19", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001aa000, .pa = 0x001aa000, .len = 0x00003000, },
	{ .name = "gcc20", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001b3000, .pa = 0x001b3000, .len = 0x00001000, },
	{ .name = "gcc21", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x001b5000, .pa = 0x001b5000, .len = 0x00001000, },
	{ .name = "ipc_core", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00403000, .pa = 0x00403000, .len = 0x00001000, },
	{ .name = "ipc_core1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00405000, .pa = 0x00405000, .len = 0x00001000, },
	{ .name = "ipc_core2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00443000, .pa = 0x00443000, .len = 0x00001000, },
	{ .name = "ipc_core3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00483000, .pa = 0x00483000, .len = 0x00001000, },
	{ .name = "ipc_core4", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x004c3000, .pa = 0x004c3000, .len = 0x00001000, },
	{ .name = "ipc_config", .flags = IOMMU_READ,
		.da = 0x004fc000, .pa = 0x004fc000, .len = 0x00001000, },
	{ .name = "qtb_noc_lpass", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00506000, .pa = 0x00506000, .len = 0x00007000, },
	{ .name = "ahb2phy_1_eud_mode_manag", .flags = IOMMU_READ,
		.da = 0x00fd1000, .pa = 0x00fd1000, .len = 0x00002000, },
	{ .name = "ahb2phy_1_usb2phy_ss_0_u", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x00fd3000, .pa = 0x00fd3000, .len = 0x00001000, },
	{ .name = "rng_cm_cm_prng_cm", .flags = IOMMU_READ,
		.da = 0x010c0000, .pa = 0x010c0000, .len = 0x00001000, },
	{ .name = "rng_ee4_ee4_prng_sub", .flags = IOMMU_READ,
		.da = 0x010c4000, .pa = 0x010c4000, .len = 0x00001000, },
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
	{ .name = "tcsr_tcsr_mutex", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01f40000, .pa = 0x01f40000, .len = 0x00040000, },
	{ .name = "tcsr_tcsr_regs", .flags = IOMMU_READ,
		.da = 0x01fc0000, .pa = 0x01fc0000, .len = 0x00010000, },
	{ .name = "tcsr_tcsr_regs1", .flags = IOMMU_READ,
		.da = 0x01fd1000, .pa = 0x01fd1000, .len = 0x00018000, },
	{ .name = "tcsr_tcsr_regs2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x01fe9000, .pa = 0x01fe9000, .len = 0x00001000, },
	{ .name = "tcsr_tcsr_regs3", .flags = IOMMU_READ,
		.da = 0x01fea000, .pa = 0x01fea000, .len = 0x00006000, },
	{ .name = "lpass_lpicx_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x07447000, .pa = 0x07447000, .len = 0x00007000, },
	{ .name = "lpass_lpicx_noc1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x07468000, .pa = 0x07468000, .len = 0x00001000, },
	{ .name = "lpass_ag_noc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x07e4d000, .pa = 0x07e4d000, .len = 0x00002000, },
	{ .name = "usb4_ss_usb3_drd_sp_2_us", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0a000000, .pa = 0x0a000000, .len = 0x00003000, },
	{ .name = "usb2_dwc_usb3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0a200000, .pa = 0x0a200000, .len = 0x00003000, },
	{ .name = "usb3_mp_dwc_usb3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0a400000, .pa = 0x0a400000, .len = 0x00003000, },
	{ .name = "usb4_ss_usb3_drd_sp_0_us", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0a600000, .pa = 0x0a600000, .len = 0x00003000, },
	{ .name = "usb4_ss_usb3_drd_sp_1_us", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0a800000, .pa = 0x0a800000, .len = 0x00003000, },
	{ .name = "mdss", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0ae00000, .pa = 0x0ae00000, .len = 0x000c0000, },
	{ .name = "rpmh_pdc_audio_audio_pdc", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0b250000, .pa = 0x0b250000, .len = 0x00010000, },
	{ .name = "rpmh_pdc_grp1_grp1_pdc_s", .flags = IOMMU_READ,
		.da = 0x0b5f1000, .pa = 0x0b5f1000, .len = 0x00001000, },
	{ .name = "rpmh_bcm_bcm_status", .flags = IOMMU_READ,
		.da = 0x0bbf0000, .pa = 0x0bbf0000, .len = 0x00002000, },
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
	{ .name = "pmic_arb_chnls", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0c500000, .pa = 0x0c500000, .len = 0x00400000, },
	{ .name = "tlmm", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x0f000000, .pa = 0x0f000000, .len = 0x01000000, },
	{ .name = "qdss_csr", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10001000, .pa = 0x10001000, .len = 0x00002000, },
	{ .name = "qdss_in_fun0_in_fun0_cxa", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10041000, .pa = 0x10041000, .len = 0x00002000, },
	{ .name = "qdss_merg_fun_merg_fun_c", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10045000, .pa = 0x10045000, .len = 0x00002000, },
	{ .name = "qdss_etr1_etr1_cxtmc_r64", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x1004f000, .pa = 0x1004f000, .len = 0x00001000, },
	{ .name = "qdss_aoss_apb_fun0_fun0_", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10b04000, .pa = 0x10b04000, .len = 0x00002000, },
	{ .name = "qdss_aoss_apb_swaocsr_sw", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10b11000, .pa = 0x10b11000, .len = 0x00001000, },
	{ .name = "qdss_ddrss_lpi_ddrss_lpi", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10b20000, .pa = 0x10b20000, .len = 0x00005000, },
	{ .name = "qdss_lpass_lpi_lpass_lpi", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x10b40000, .pa = 0x10b40000, .len = 0x00020000, },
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
	{ .name = "llcc0_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25003000, .pa = 0x25003000, .len = 0x00001000, },
	{ .name = "llcc0_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25006000, .pa = 0x25006000, .len = 0x00001000, },
	{ .name = "llcc0_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2500c000, .pa = 0x2500c000, .len = 0x00004000, },
	{ .name = "llcc0_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25016000, .pa = 0x25016000, .len = 0x00001000, },
	{ .name = "llcc0_trp4", .flags = IOMMU_READ,
		.da = 0x25021000, .pa = 0x25021000, .len = 0x00001000, },
	{ .name = "llcc0_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25025000, .pa = 0x25025000, .len = 0x00001000, },
	{ .name = "llcc1_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25203000, .pa = 0x25203000, .len = 0x00001000, },
	{ .name = "llcc1_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25206000, .pa = 0x25206000, .len = 0x00001000, },
	{ .name = "llcc1_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2520c000, .pa = 0x2520c000, .len = 0x00004000, },
	{ .name = "llcc1_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25216000, .pa = 0x25216000, .len = 0x00001000, },
	{ .name = "llcc1_trp4", .flags = IOMMU_READ,
		.da = 0x25221000, .pa = 0x25221000, .len = 0x00001000, },
	{ .name = "llcc1_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25225000, .pa = 0x25225000, .len = 0x00001000, },
	{ .name = "llcc2_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25403000, .pa = 0x25403000, .len = 0x00001000, },
	{ .name = "llcc2_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25406000, .pa = 0x25406000, .len = 0x00001000, },
	{ .name = "llcc2_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2540c000, .pa = 0x2540c000, .len = 0x00004000, },
	{ .name = "llcc2_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25416000, .pa = 0x25416000, .len = 0x00001000, },
	{ .name = "llcc2_trp4", .flags = IOMMU_READ,
		.da = 0x25421000, .pa = 0x25421000, .len = 0x00001000, },
	{ .name = "llcc2_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25425000, .pa = 0x25425000, .len = 0x00001000, },
	{ .name = "llcc3_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25603000, .pa = 0x25603000, .len = 0x00001000, },
	{ .name = "llcc3_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25606000, .pa = 0x25606000, .len = 0x00001000, },
	{ .name = "llcc3_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2560c000, .pa = 0x2560c000, .len = 0x00004000, },
	{ .name = "llcc3_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25616000, .pa = 0x25616000, .len = 0x00001000, },
	{ .name = "llcc3_trp4", .flags = IOMMU_READ,
		.da = 0x25621000, .pa = 0x25621000, .len = 0x00001000, },
	{ .name = "llcc3_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25625000, .pa = 0x25625000, .len = 0x00001000, },
	{ .name = "llcc4_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25803000, .pa = 0x25803000, .len = 0x00001000, },
	{ .name = "llcc4_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25806000, .pa = 0x25806000, .len = 0x00001000, },
	{ .name = "llcc4_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2580c000, .pa = 0x2580c000, .len = 0x00004000, },
	{ .name = "llcc4_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25816000, .pa = 0x25816000, .len = 0x00001000, },
	{ .name = "llcc4_trp4", .flags = IOMMU_READ,
		.da = 0x25821000, .pa = 0x25821000, .len = 0x00001000, },
	{ .name = "llcc4_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25825000, .pa = 0x25825000, .len = 0x00001000, },
	{ .name = "llcc5_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25a03000, .pa = 0x25a03000, .len = 0x00001000, },
	{ .name = "llcc5_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25a06000, .pa = 0x25a06000, .len = 0x00001000, },
	{ .name = "llcc5_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25a0c000, .pa = 0x25a0c000, .len = 0x00004000, },
	{ .name = "llcc5_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25a16000, .pa = 0x25a16000, .len = 0x00001000, },
	{ .name = "llcc5_trp4", .flags = IOMMU_READ,
		.da = 0x25a21000, .pa = 0x25a21000, .len = 0x00001000, },
	{ .name = "llcc5_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25a25000, .pa = 0x25a25000, .len = 0x00001000, },
	{ .name = "llcc6_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25c03000, .pa = 0x25c03000, .len = 0x00001000, },
	{ .name = "llcc6_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25c06000, .pa = 0x25c06000, .len = 0x00001000, },
	{ .name = "llcc6_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25c0c000, .pa = 0x25c0c000, .len = 0x00004000, },
	{ .name = "llcc6_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25c16000, .pa = 0x25c16000, .len = 0x00001000, },
	{ .name = "llcc6_trp4", .flags = IOMMU_READ,
		.da = 0x25c21000, .pa = 0x25c21000, .len = 0x00001000, },
	{ .name = "llcc6_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25c25000, .pa = 0x25c25000, .len = 0x00001000, },
	{ .name = "llcc7_trp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25e03000, .pa = 0x25e03000, .len = 0x00001000, },
	{ .name = "llcc7_trp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25e06000, .pa = 0x25e06000, .len = 0x00001000, },
	{ .name = "llcc7_trp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25e0c000, .pa = 0x25e0c000, .len = 0x00004000, },
	{ .name = "llcc7_trp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25e16000, .pa = 0x25e16000, .len = 0x00001000, },
	{ .name = "llcc7_trp4", .flags = IOMMU_READ,
		.da = 0x25e21000, .pa = 0x25e21000, .len = 0x00001000, },
	{ .name = "llcc7_trp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x25e25000, .pa = 0x25e25000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_ortrp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x26003000, .pa = 0x26003000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_ortrp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x26006000, .pa = 0x26006000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_ortrp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2600c000, .pa = 0x2600c000, .len = 0x00004000, },
	{ .name = "llcc_broadcast_ortrp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x26016000, .pa = 0x26016000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_ortrp4", .flags = IOMMU_READ,
		.da = 0x26021000, .pa = 0x26021000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_ortrp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x26025000, .pa = 0x26025000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_orlcp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x260a6000, .pa = 0x260a6000, .len = 0x00002000, },
	{ .name = "llcc_broadcast_andtrp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x26203000, .pa = 0x26203000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_andtrp1", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x26206000, .pa = 0x26206000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_andtrp2", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x2620c000, .pa = 0x2620c000, .len = 0x00004000, },
	{ .name = "llcc_broadcast_andtrp3", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x26216000, .pa = 0x26216000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_andtrp4", .flags = IOMMU_READ,
		.da = 0x26221000, .pa = 0x26221000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_andtrp5", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x26225000, .pa = 0x26225000, .len = 0x00001000, },
	{ .name = "llcc_broadcast_andlcp", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x262a6000, .pa = 0x262a6000, .len = 0x00002000, },
	{ .name = "cmd_db", .flags = IOMMU_READ,
		.da = 0x81c60000, .pa = 0x81c60000, .len = 0x00020000, },
	{ .name = "adsp_mhi", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x81f00000, .pa = 0x81f00000, .len = 0x00020000, },
	{ .name = "power_limits", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0x81f30000, .pa = 0x81f30000, .len = 0x00008000, },
	{ .name = "llcc_lpi", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0xff800000, .pa = 0xff800000, .len = 0x00600000, },
	{ .name = "smem", .flags = IOMMU_READ | IOMMU_WRITE,
		.da = 0xffe00000, .pa = 0xffe00000, .len = 0x00200000, },
};

static vaddr_t lpass_base(struct qcom_pas_data *data)
{
	return io_pa_or_va(&data->base, data->size);
}

static TEE_Result lpass_dtb_start(struct qcom_pas_data *data)
{
	vaddr_t base = lpass_base(data);
	TEE_Result res = TEE_SUCCESS;

	if (!base)
		return TEE_ERROR_GENERIC;

	/* The ADSP does not start on the LPASS boot state */
	res = qcom_clock_pas_reset(data->clk_group);
	if (res)
		return res;

	res = qcom_clock_enable(data->clk_group);
	if (res)
		return res;

	return q6ss_set_dtb_params(base + LPASS_QDSP6SS, data->fw_base,
				   data->fw_size);
}

static TEE_Result lpass_fw_start(struct qcom_pas_data *data)
{
	vaddr_t base = lpass_base(data);

	if (!base)
		return TEE_ERROR_GENERIC;

	/* Boot from RST_EVB, not from the fused EVB */
	q6ss_set_boot_addr(base + LPASS_QDSP6SS, data->fw_base);
	io_clrbits32(base + LPASS_EFUSE_Q6SS_EVB_SEL, BIT(0));
	io_clrbits32(base + LPASS_ALT_RESET_Q6SS, BIT(0));
	dsb();

	return q6ss_boot(base + LPASS_QDSP6SS, true);
}

/*
 * The PAS core shuts the image down first (depends_on), which resets the
 * subsystem; the next DTB stage sets the clocks up again.
 */
static TEE_Result lpass_dtb_shutdown(struct qcom_pas_data *data __unused)
{
	return TEE_SUCCESS;
}

const struct qcom_pas_ops lpass_dtb_ops = {
	.fw_start = lpass_dtb_start,
	.fw_shutdown = lpass_dtb_shutdown,
};

const struct qcom_pas_ops lpass_ops = {
	.fw_start = lpass_fw_start,
	.devmem = lpass_mem_res,
	.devmem_num = ARRAY_SIZE(lpass_mem_res),
};
