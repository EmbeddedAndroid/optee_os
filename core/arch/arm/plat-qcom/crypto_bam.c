// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <initcall.h>
#include <io.h>
#include <mm/core_memprot.h>
#include <platform_config.h>
#include <trace.h>
#include <util.h>

/*
 * The global registers of the crypto engine BAM only accept secure writes,
 * so the normal world finds the BAM disabled unless the secure world
 * enables it. Bring it up the way the GPCE BAM driver does and leave the
 * pipes to their owners.
 */

#define BAM_CTRL			0x0
#define BAM_DESC_CNT_TRSHLD		0x8
#define BAM_CNFG_BITS			0x7c

#define BAM_CTRL_SW_RST			BIT(0)
#define BAM_CTRL_EN			BIT(1)
#define BAM_CTRL_LOCAL_CLK_GATING	GENMASK_32(18, 17)

#define BAM_DESC_CNT_TRSHLD_DEFAULT	4
#define BAM_CNFG_BITS_DEFAULT		0xfffff004

register_phys_mem_pgdir(MEM_AREA_IO_SEC, CRYPTO_BAM_BASE, CRYPTO_BAM_SIZE);

static TEE_Result crypto_bam_init(void)
{
	vaddr_t va = (vaddr_t)phys_to_virt(CRYPTO_BAM_BASE, MEM_AREA_IO_SEC,
					   CRYPTO_BAM_SIZE);

	if (!va)
		return TEE_ERROR_GENERIC;

	if (!(io_read32_off(va, BAM_CTRL) & BAM_CTRL_EN)) {
		io_setbits32(va + BAM_CTRL, BAM_CTRL_SW_RST);
		io_clrbits32(va + BAM_CTRL, BAM_CTRL_SW_RST);
		io_write32_off_field(va, BAM_CTRL, BAM_CTRL_LOCAL_CLK_GATING,
				     1);
		io_setbits32(va + BAM_CTRL, BAM_CTRL_EN);
		io_write32_off(va, BAM_DESC_CNT_TRSHLD,
			       BAM_DESC_CNT_TRSHLD_DEFAULT);
		io_write32_off(va, BAM_CNFG_BITS, BAM_CNFG_BITS_DEFAULT);
	}

	IMSG("crypto BAM %#" PRIxPA ": ctrl %#" PRIx32, (paddr_t)CRYPTO_BAM_BASE,
	     io_read32_off(va, BAM_CTRL));

	return TEE_SUCCESS;
}
driver_init(crypto_bam_init);
