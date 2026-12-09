// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * Self-test of the MMU-500 driver on a register image in RAM: an SMMU
 * with 16 stream match groups and 8 context banks.
 */

#include <drivers/qcom/smmu.h>
#include <initcall.h>
#include <io.h>
#include <malloc.h>
#include <mm/core_mmu.h>
#include <string.h>
#include <trace.h>
#include <util.h>

/* NUMPAGENDXB 2: 8 global, 8 bank pages */
#define IMG_PAGES		16
#define IDR1_IMG		(SHIFT_U32(2, 28) | 8)
#define GR0_SCR0		0x0
#define GR0_IDR0		0x20
#define GR0_IDR1		0x24
#define GR0_SMR(n)		(0x800 + (n) * 4)
#define GR0_S2CR(n)		(0xc00 + (n) * 4)
#define GR1_CBAR(n)		(SMALL_PAGE_SIZE + (n) * 4)
#define GR1_CBA2R(n)		(SMALL_PAGE_SIZE + 0x800 + (n) * 4)
#define CB(n)			((8 + (n)) * SMALL_PAGE_SIZE)
#define CB_SCTLR		0x0
#define CB_TTBR0		0x20
#define CB_TCR			0x30
#define CB_TLBIIPAS2		0x630
#define SMR(id, mask)		(SHIFT_U32(mask, 16) | (id))
#define VALID			BIT32(31)

static unsigned int pass;
static unsigned int fail;

#define CHECK(cond) do { \
		if (cond) { \
			pass++; \
		} else { \
			fail++; \
			EMSG("qcom-smmu selftest: line %d: %s", \
			     __LINE__, #cond); \
		} \
	} while (0)

static uint32_t rd(vaddr_t b, size_t off)
{
	return io_read32(b + off);
}

static bool maps(struct qcom_smmu_stream *s, uint64_t iova, paddr_t want,
		 uint32_t want_prot)
{
	paddr_t pa = 0;
	uint32_t prot = 0;

	return !qcom_smmu_iova_to_phys(s, iova, &pa, &prot) && pa == want &&
	       prot == want_prot;
}

static bool unmapped(struct qcom_smmu_stream *s, uint64_t iova)
{
	paddr_t pa = 0;
	uint32_t prot = 0;

	return qcom_smmu_iova_to_phys(s, iova, &pa, &prot) ==
	       TEE_ERROR_ITEM_NOT_FOUND;
}

static void run(vaddr_t b)
{
	/* The Eliza secure streams: iris bitstream, iris pixel pair, camera */
	static const struct qcom_smmu_stream_desc desc[] = {
		{ .smr = { SMR(0x1941, 0x4) }, .nr_smr = 1 },
		{ .smr = { SMR(0x1944, 0), SMR(0x1943, 0) }, .nr_smr = 2 },
		{ .smr = { SMR(0x1810, 0x420) }, .nr_smr = 1 },
	};
	const uint32_t rw = QCOM_SMMU_READ | QCOM_SMMU_WRITE;
	struct qcom_smmu_stream *s0 = NULL;
	struct qcom_smmu_stream *s1 = NULL;
	struct qcom_smmu_stream *s2 = NULL;
	struct qcom_smmu *smmu = NULL;
	struct qcom_smmu *other = NULL;
	uint32_t out[4] = { };
	unsigned int intact = 0;
	size_t base_used = 0;

	io_write32(b + GR0_IDR0, 16);
	io_write32(b + GR0_IDR1, IDR1_IMG);
	io_write32(b + GR0_SCR0, BIT32(21) | BIT32(0));
	/* Someone else's stream match, below the top */
	io_write32(b + GR0_SMR(3), VALID | SMR(0x55, 0));
	io_write32(b + GR0_S2CR(3), SHIFT_U32(2, 16));

	/* Bad descriptions are refused before anything is written */
	CHECK(qcom_smmu_probe(b, 0xf0, desc, 0, 8, &other) ==
	      TEE_ERROR_BAD_PARAMETERS);
	CHECK(qcom_smmu_probe(b, 0xfe, desc, 3, 8, &other) ==
	      TEE_ERROR_BAD_PARAMETERS);
	CHECK(rd(b, GR0_SMR(15)) == 0);

	/* Claim and park: groups 12 to 15, banks 5 to 7, VMIDs 0xf0 to 0xf2 */
	CHECK(qcom_smmu_probe(b, 0xf0, desc, 3, 8, &smmu) == TEE_SUCCESS);
	if (!smmu)
		return;
	s0 = qcom_smmu_get_stream(smmu, 0);
	s1 = qcom_smmu_get_stream(smmu, 1);
	s2 = qcom_smmu_get_stream(smmu, 2);
	CHECK(s0 && s1 && s2 && !qcom_smmu_get_stream(smmu, 3));
	CHECK(rd(b, GR0_SMR(12)) == (VALID | SMR(0x1941, 0x4)));
	CHECK(rd(b, GR0_S2CR(12)) == 5);
	CHECK(rd(b, GR0_SMR(13)) == (VALID | SMR(0x1944, 0)));
	CHECK(rd(b, GR0_SMR(14)) == (VALID | SMR(0x1943, 0)));
	CHECK(rd(b, GR0_S2CR(13)) == 6 && rd(b, GR0_S2CR(14)) == 6);
	CHECK(rd(b, GR0_SMR(15)) == (VALID | SMR(0x1810, 0x420)));
	CHECK(rd(b, GR0_S2CR(15)) == 7);
	CHECK(rd(b, GR1_CBAR(5)) == 0xf0 && rd(b, GR1_CBAR(7)) == 0xf2);
	CHECK(rd(b, GR1_CBA2R(6)) == (SHIFT_U32(0xf1, 16) | 1));
	CHECK(io_read64(b + CB(5) + CB_TTBR0) != 0);
	CHECK(rd(b, CB(5) + CB_TCR) == 0x8001355c);
	CHECK(rd(b, CB(5) + CB_SCTLR) == 0x127);
	/* Nothing else was written */
	CHECK(rd(b, GR0_SMR(11)) == 0 && rd(b, GR1_CBAR(4)) == 0);
	CHECK(rd(b, GR0_SMR(3)) == (VALID | SMR(0x55, 0)));
	CHECK(rd(b, GR0_SCR0) == (BIT32(21) | BIT32(0)));
	CHECK(rd(b, GR0_IDR0) == 16 && rd(b, GR0_IDR1) == IDR1_IMG);
	base_used = qcom_smmu_pool_used(smmu);
	CHECK(base_used == 3);

	/* The groups are taken now */
	CHECK(qcom_smmu_probe(b, 0xf0, desc, 3, 8, &other) ==
	      TEE_ERROR_BAD_STATE);

	/* No grant while the SMMU does not translate; the stream survives */
	CHECK(qcom_smmu_verify(s0) == TEE_ERROR_BAD_STATE);
	io_write32(b + GR0_SCR0, BIT32(21));
	CHECK(qcom_smmu_verify(s0) == TEE_SUCCESS);
	CHECK(qcom_smmu_verify(s1) == TEE_SUCCESS);

	/* Pages */
	CHECK(qcom_smmu_map(s0, 0x10000000, 0x80000000, 3 * SMALL_PAGE_SIZE,
			    rw) == TEE_SUCCESS);
	CHECK(maps(s0, 0x10001000, 0x80001000, rw));
	CHECK(maps(s0, 0x10002abc, 0x80002abc, rw));
	CHECK(unmapped(s0, 0x10003000));
	CHECK(unmapped(s1, 0x10001000));
	CHECK(qcom_smmu_pool_used(smmu) == base_used + 2);
	/* Overlap: refused, the first map stays */
	CHECK(qcom_smmu_map(s0, 0x10002000, 0x90000000, 2 * SMALL_PAGE_SIZE,
			    rw) == TEE_ERROR_BAD_PARAMETERS);
	CHECK(maps(s0, 0x10002000, 0x80002000, rw));
	CHECK(unmapped(s0, 0x10003000));
	/* Bad arguments */
	CHECK(qcom_smmu_map(s0, 0x10100800, 0x80100000, SMALL_PAGE_SIZE, rw) ==
	      TEE_ERROR_BAD_PARAMETERS);
	CHECK(qcom_smmu_map(s0, 0x10100000, 0x80100000, SMALL_PAGE_SIZE, 0) ==
	      TEE_ERROR_BAD_PARAMETERS);
	CHECK(qcom_smmu_map(s0, BIT64(36), 0x80100000, SMALL_PAGE_SIZE, rw) ==
	      TEE_ERROR_BAD_PARAMETERS);
	CHECK(qcom_smmu_map(s0, 0x10100000, 0x80100000, 0, rw) ==
	      TEE_ERROR_BAD_PARAMETERS);

	/* A read-only 2 MiB block */
	CHECK(qcom_smmu_map(s0, 0x10200000, 0x80200000, 0x200000,
			    QCOM_SMMU_READ) == TEE_SUCCESS);
	CHECK(maps(s0, 0x103ff000, 0x803ff000, QCOM_SMMU_READ));
	CHECK(qcom_smmu_pool_used(smmu) == base_used + 2);

	/*
	 * Unmap: entries gone, the table freed, and the last invalidation is
	 * of the unhooked table's block, after its leaves
	 */
	CHECK(qcom_smmu_unmap(s0, 0x10000000, 3 * SMALL_PAGE_SIZE) ==
	      TEE_SUCCESS);
	CHECK(unmapped(s0, 0x10000000) && unmapped(s0, 0x10002000));
	CHECK(io_read64(b + CB(5) + CB_TLBIIPAS2) == (0x10000000 >> 12));
	CHECK(qcom_smmu_pool_used(smmu) == base_used + 1);
	CHECK(qcom_smmu_unmap(s0, 0x10000000, SMALL_PAGE_SIZE) ==
	      TEE_ERROR_ITEM_NOT_FOUND);
	/* Part of a block is refused: the whole block would stay mapped */
	CHECK(qcom_smmu_unmap(s0, 0x10201000, SMALL_PAGE_SIZE) ==
	      TEE_ERROR_BAD_PARAMETERS);
	CHECK(qcom_smmu_unmap(s0, 0x10200000, SMALL_PAGE_SIZE) ==
	      TEE_ERROR_BAD_PARAMETERS);
	CHECK(maps(s0, 0x10201000, 0x80201000, QCOM_SMMU_READ));
	CHECK(qcom_smmu_unmap(s0, 0x10200000, 0x200000) == TEE_SUCCESS);
	CHECK(io_read64(b + CB(5) + CB_TLBIIPAS2) == (0x10200000 >> 12));
	CHECK(unmapped(s0, 0x10200000));

	/* Table pool exhaustion: refused, earlier maps intact */
	CHECK(qcom_smmu_map(s1, 0x40000000, 0x81000000, SMALL_PAGE_SIZE, rw) ==
	      TEE_SUCCESS);
	CHECK(qcom_smmu_map(s1, 0x80000000, 0x82000000, SMALL_PAGE_SIZE, rw) ==
	      TEE_SUCCESS);
	CHECK(qcom_smmu_map(s2, 0xc0000000, 0x83000000, SMALL_PAGE_SIZE, rw) ==
	      TEE_ERROR_OUT_OF_MEMORY);
	CHECK(maps(s1, 0x40000000, 0x81000000, rw));
	CHECK(maps(s1, 0x80000000, 0x82000000, rw));
	CHECK(unmapped(s2, 0xc0000000));

	/* An entry changed under the driver: the stream is refused for good */
	io_write32(b + GR0_S2CR(14), 7);
	CHECK(qcom_smmu_verify(s1) == TEE_ERROR_BAD_STATE);
	CHECK(qcom_smmu_map(s1, 0x40001000, 0x81001000, SMALL_PAGE_SIZE, rw) ==
	      TEE_ERROR_BAD_STATE);
	io_write32(b + GR0_S2CR(14), 6);
	CHECK(qcom_smmu_verify(s1) == TEE_ERROR_BAD_STATE);
	CHECK(qcom_smmu_verify(s0) == TEE_SUCCESS);
	io_write32(b + CB(7) + CB_SCTLR, 0);
	CHECK(qcom_smmu_verify(s2) == TEE_ERROR_BAD_STATE);
	io_write32(b + GR1_CBAR(5), 0x10);
	CHECK(qcom_smmu_verify(s0) == TEE_ERROR_BAD_STATE);

	/* Rearm: refused in global bypass, then everything programmed again */
	io_write32(b + GR0_SCR0, BIT32(21) | BIT32(0));
	CHECK(qcom_smmu_rearm(s1, &intact) == TEE_ERROR_BAD_STATE);
	io_write32(b + GR0_SCR0, BIT32(21));
	io_write32(b + GR0_S2CR(13), SHIFT_U32(1, 16));
	CHECK(qcom_smmu_rearm(s1, &intact) == TEE_SUCCESS && intact == 1);
	CHECK(rd(b, GR0_S2CR(13)) == 6 && rd(b, GR0_S2CR(14)) == 6);
	CHECK(rd(b, GR0_SMR(13)) == (VALID | SMR(0x1944, 0)));
	CHECK(qcom_smmu_verify(s1) == TEE_SUCCESS);
	/* Its stage 2 was kept */
	CHECK(maps(s1, 0x40000000, 0x81000000, rw));
	CHECK(qcom_smmu_rearm(s0, &intact) == TEE_SUCCESS && intact == 1);
	CHECK(rd(b, GR1_CBAR(5)) == 0xf0);

	/*
	 * Register windows: device memory, never without an access right.
	 * In the 2 MiB of an existing table: the pool is used up.
	 */
	CHECK(qcom_smmu_map(s1, 0x40100000, 0x00100000, SMALL_PAGE_SIZE,
			    QCOM_SMMU_DEVICE) == TEE_ERROR_BAD_PARAMETERS);
	CHECK(qcom_smmu_map(s1, 0x40100000, 0x00100000, SMALL_PAGE_SIZE,
			    QCOM_SMMU_DEVICE | QCOM_SMMU_READ) == TEE_SUCCESS);
	CHECK(maps(s1, 0x40100000, 0x00100000,
		   QCOM_SMMU_DEVICE | QCOM_SMMU_READ));
	CHECK(qcom_smmu_map(s1, 0x40101000, 0x00101000, SMALL_PAGE_SIZE,
			    BIT32(3) | QCOM_SMMU_READ) ==
	      TEE_ERROR_BAD_PARAMETERS);
	CHECK(unmapped(s1, 0x40101000));

	/* The slice as the hypervisor sees it: nothing merges here */
	CHECK(qcom_smmu_slice_entry(smmu, 0, out) == TEE_SUCCESS);
	CHECK(out[2] == (12 | SHIFT_U32(4, 16)) &&
	      out[3] == (5 | SHIFT_U32(3, 16)));
	CHECK(qcom_smmu_slice_entry(smmu, 1, out) == TEE_SUCCESS);
	CHECK(out[0] == (0xf0 | SHIFT_U32(3, 16)) && out[1] == 4);
	CHECK(qcom_smmu_slice_entry(smmu, 2 + 3, out) == TEE_SUCCESS);
	CHECK(qcom_smmu_slice_entry(smmu, 2 + 4, out) ==
	      TEE_ERROR_ITEM_NOT_FOUND);
}

/*
 * The Eliza slice with the firmware streams: iris firmware 0x1942 and the
 * iris pixel stream 0x1943 are reported as one match, the ADSP pair is not
 * (0x1000 and 0x100c differ in two bits; masking them would catch the
 * host's 0x1004 and 0x1008)
 */
static void run_slice(vaddr_t b)
{
	static const struct qcom_smmu_stream_desc desc[] = {
		{ .smr = { SMR(0x1943, 0) }, .nr_smr = 1 },
		{ .smr = { SMR(0x1000, 0), SMR(0x100c, 0) }, .nr_smr = 2,
		  .tag = 1 },
		{ .smr = { SMR(0x1942, 0) }, .nr_smr = 1, .tag = 9 },
	};
	struct qcom_smmu *smmu = NULL;
	uint32_t out[4] = { };
	uint32_t seen = 0;
	unsigned int k = 0;

	io_write32(b + GR0_IDR0, 16);
	io_write32(b + GR0_IDR1, IDR1_IMG);
	CHECK(qcom_smmu_probe(b, 0xf0, desc, 3, 8, &smmu) == TEE_SUCCESS);
	if (!smmu)
		return;
	CHECK(qcom_smmu_slice_entry(smmu, 0, out) == TEE_SUCCESS);
	CHECK(out[2] == (12 | SHIFT_U32(4, 16)) &&
	      out[3] == (5 | SHIFT_U32(3, 16)));
	CHECK(qcom_smmu_slice_entry(smmu, 1, out) == TEE_SUCCESS);
	CHECK(out[0] == (0xf0 | SHIFT_U32(3, 16)) && out[1] == 3);
	for (k = 0; k < 3; k++) {
		CHECK(qcom_smmu_slice_entry(smmu, 2 + k, out) == TEE_SUCCESS);
		if (out[0] == SMR(0x1942, 1) && out[1] >= 5 && out[1] <= 7)
			seen |= BIT32(0);
		if (out[0] == SMR(0x1000, 0) && out[1] == 6 && out[2] == 1)
			seen |= BIT32(1);
		if (out[0] == SMR(0x100c, 0) && out[1] == 6 && out[2] == 1)
			seen |= BIT32(2);
	}
	CHECK(seen == 7);
	CHECK(qcom_smmu_slice_entry(smmu, 2 + 3, out) ==
	      TEE_ERROR_ITEM_NOT_FOUND);
}

static TEE_Result qcom_smmu_selftest(void)
{
	void *img = memalign(SMALL_PAGE_SIZE, IMG_PAGES * SMALL_PAGE_SIZE);

	if (!img) {
		EMSG("qcom-smmu selftest: no memory");
		return TEE_SUCCESS;
	}
	memset(img, 0, IMG_PAGES * SMALL_PAGE_SIZE);
	run((vaddr_t)img);
	memset(img, 0, IMG_PAGES * SMALL_PAGE_SIZE);
	run_slice((vaddr_t)img);
	free(img);
	IMSG("qcom-smmu selftest: pass %u fail %u", pass, fail);

	return TEE_SUCCESS;
}
driver_init_late(qcom_smmu_selftest);
