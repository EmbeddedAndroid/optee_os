// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <arm.h>
#include <assert.h>
#include <drivers/qcom/smmu.h>
#include <io.h>
#include <kernel/cache_helpers.h>
#include <kernel/delay.h>
#include <kernel/spinlock.h>
#include <kernel/thread_spmc.h>
#include <malloc.h>
#include <mm/core_memprot.h>
#include <mm/core_mmu.h>
#include <mm/page_alloc.h>
#include <optee_ffa.h>
#include <string.h>
#include <trace.h>
#include <util.h>

#define GR0_SCR0			0x0
#define  SCR0_CLIENTPD			BIT32(0)
#define GR0_IDR0			0x20
#define  IDR0_EXIDS			BIT32(8)
#define  IDR0_NUMSMRG			GENMASK_32(7, 0)
#define GR0_IDR1			0x24
#define  IDR1_PAGESIZE			BIT32(31)
#define  IDR1_NUMPAGENDXB_SHIFT		28
#define  IDR1_NUMPAGENDXB_MASK		0x7
#define  IDR1_NUMCB			GENMASK_32(7, 0)
#define GR0_SMR(n)			(0x800 + (n) * 4)
#define  SMR_VALID			BIT32(31)
#define  SMR_MASK_ID			GENMASK_32(30, 0)
#define GR0_S2CR(n)			(0xc00 + (n) * 4)
#define  S2CR_TYPE_SHIFT		16
#define  S2CR_TYPE_TRANS		0
#define  S2CR_CBNDX			GENMASK_32(7, 0)
#define GR1_CBAR(n)			((n) * 4)
#define  CBAR_TYPE_S2			0
#define GR1_CBA2R(n)			(0x800 + (n) * 4)
#define  CBA2R_VA64			BIT32(0)
#define  CBA2R_VMID16_SHIFT		16
#define CB_SCTLR			0x0
#define  CB_SCTLR_M			BIT32(0)
#define  CB_SCTLR_TRE			BIT32(1)
#define  CB_SCTLR_AFE			BIT32(2)
#define  CB_SCTLR_CFRE			BIT32(5)
#define  CB_SCTLR_HUPCF			BIT32(8)
#define CB_TTBR0			0x20
#define CB_TCR				0x30
#define CB_FSR				0x58
#define  CB_FSR_FAULT			(GENMASK_32(8, 1) | BIT32(30) | \
					 BIT32(31))
#define CB_FAR				0x60
#define CB_TLBIIPAS2			0x630
#define CB_TLBSYNC			0x7f0
#define CB_TLBSTATUS			0x7f4
#define  TLBSTATUS_SACTIVE		BIT32(0)

/*
 * Faults abort the transaction and are not signalled (no CFIE): a parked
 * stream is quiet. HUPCF: an outstanding fault must not stall the bank.
 */
#define BANK_SCTLR	(CB_SCTLR_HUPCF | CB_SCTLR_CFRE | CB_SCTLR_AFE | \
			 CB_SCTLR_TRE | CB_SCTLR_M)

/* VTCR format: 36-bit IPA and PA, 4 KiB granule, walk from level 1, WBWA IS */
#define S2_VTCR		(BIT32(31) | SHIFT_U32(1, 16) | SHIFT_U32(3, 12) | \
			 SHIFT_U32(1, 10) | SHIFT_U32(1, 8) | \
			 SHIFT_U32(1, 6) | 28)
#define S2_IPA_BITS	36

/* Stage 2 descriptors, MemAttr in the encoding without FWB */
#define S2_TABLE	3ULL
#define S2_BLOCK	1ULL
#define S2_PAGE		3ULL
#define S2_TYPE_MASK	3ULL
#define S2_AF		BIT64(10)
#define S2_SH_IS	SHIFT_U64(3, 8)
#define S2_AP_R		BIT64(6)
#define S2_AP_W		BIT64(7)
#define S2_NORMAL_WB	SHIFT_U64(0xf, 2)
#define S2_DEVICE_NGNRE	SHIFT_U64(0x1, 2)
#define S2_MEMATTR_MASK	SHIFT_U64(0xf, 2)
#define S2_OA_MASK	GENMASK_64(S2_IPA_BITS - 1, 12)
#define PTRS		(SMALL_PAGE_SIZE / sizeof(uint64_t))
#define BLOCK_SIZE	BIT64(21)

#define TLB_SYNC_US	100000

#define MAX_INSTANCES	2
#define MAX_SLICE_SMR	64

struct qcom_smmu_stream {
	struct qcom_smmu *smmu;
	uint32_t smr[QCOM_SMMU_MAX_SMR];
	unsigned int nr_smr;
	uint32_t tag;
	unsigned int smr0;
	unsigned int cb;
	uint32_t vmid;
	uint64_t *l1;
	paddr_t l1_pa;
	bool dead;
};

struct qcom_smmu {
	paddr_t pa;
	unsigned int smr_first;
	unsigned int nr_smr;
	vaddr_t gr0;
	vaddr_t gr1;
	vaddr_t cb0;
	unsigned int lock;
	vaddr_t pool;
	paddr_t pool_pa;
	size_t pool_pages;
	size_t pool_used;
	uint8_t *pool_map;
	size_t nr_streams;
	struct qcom_smmu_stream *streams;
};

static struct qcom_smmu *instances[MAX_INSTANCES];
static size_t nr_instances;

static vaddr_t cb_va(struct qcom_smmu *smmu, unsigned int cb)
{
	return smmu->cb0 + cb * SMALL_PAGE_SIZE;
}

static void clean_pte(uint64_t *pte)
{
	dcache_clean_range(pte, sizeof(*pte));
}

static uint64_t *table_alloc(struct qcom_smmu *smmu, paddr_t *pa)
{
	size_t i = 0;
	vaddr_t va = 0;

	for (i = 0; i < smmu->pool_pages; i++)
		if (!smmu->pool_map[i])
			break;
	if (i == smmu->pool_pages)
		return NULL;

	smmu->pool_map[i] = 1;
	smmu->pool_used++;
	va = smmu->pool + i * SMALL_PAGE_SIZE;
	memset((void *)va, 0, SMALL_PAGE_SIZE);
	dcache_clean_range((void *)va, SMALL_PAGE_SIZE);
	*pa = smmu->pool_pa + i * SMALL_PAGE_SIZE;

	return (uint64_t *)va;
}

static void table_free(struct qcom_smmu *smmu, uint64_t *t)
{
	size_t i = ((vaddr_t)t - smmu->pool) / SMALL_PAGE_SIZE;

	assert(i < smmu->pool_pages && smmu->pool_map[i]);
	smmu->pool_map[i] = 0;
	smmu->pool_used--;
}

static uint64_t *table_va(struct qcom_smmu *smmu, uint64_t desc)
{
	return (uint64_t *)(smmu->pool + ((desc & S2_OA_MASK) - smmu->pool_pa));
}

/* The next level table of @tbl[@idx], allocated if @alloc */
static uint64_t *table_next(struct qcom_smmu *smmu, uint64_t *tbl, size_t idx,
			    bool alloc)
{
	uint64_t *next = NULL;
	paddr_t pa = 0;

	if ((tbl[idx] & S2_TYPE_MASK) == S2_TABLE)
		return table_va(smmu, tbl[idx]);
	if (tbl[idx] || !alloc)
		return NULL;

	next = table_alloc(smmu, &pa);
	if (next) {
		tbl[idx] = pa | S2_TABLE;
		clean_pte(tbl + idx);
	}

	return next;
}

static TEE_Result tlb_sync(struct qcom_smmu_stream *s)
{
	vaddr_t cbv = cb_va(s->smmu, s->cb);
	uint64_t t = timeout_init_us(TLB_SYNC_US);

	io_write32(cbv + CB_TLBSYNC, 0);
	while (io_read32(cbv + CB_TLBSTATUS) & TLBSTATUS_SACTIVE)
		if (timeout_elapsed(t))
			return TEE_ERROR_BUSY;

	return TEE_SUCCESS;
}

/* Clear the leaf for @iova, if any, and return its size (0: none) */
static size_t clear_leaf(struct qcom_smmu_stream *s, uint64_t iova)
{
	struct qcom_smmu *smmu = s->smmu;
	uint64_t *l2 = table_next(smmu, s->l1, iova >> 30, false);
	uint64_t *l3 = NULL;
	uint64_t *e = NULL;

	if (!l2)
		return 0;
	e = l2 + ((iova >> 21) & (PTRS - 1));
	if ((*e & S2_TYPE_MASK) == S2_BLOCK) {
		if (iova & (BLOCK_SIZE - 1))
			return 0;
		*e = 0;
		clean_pte(e);
		io_write64(cb_va(smmu, s->cb) + CB_TLBIIPAS2, iova >> 12);
		return BLOCK_SIZE;
	}
	l3 = table_next(smmu, l2, (iova >> 21) & (PTRS - 1), false);
	if (!l3)
		return 0;
	e = l3 + ((iova >> 12) & (PTRS - 1));
	if (!*e)
		return 0;
	*e = 0;
	clean_pte(e);
	io_write64(cb_va(smmu, s->cb) + CB_TLBIIPAS2, iova >> 12);
	return SMALL_PAGE_SIZE;
}

#define FREE_BATCH	16

/*
 * Free the level 3 tables of [iova, end) that no longer map anything. The
 * walk cache may still hold the level 2 entry that pointed at a table:
 * unhook, invalidate that IPA (TLBIIPAS2 covers every level), sync, and
 * only then free. A table whose invalidation did not complete is never
 * reused.
 */
static void free_empty(struct qcom_smmu_stream *s, uint64_t iova, uint64_t end)
{
	struct qcom_smmu *smmu = s->smmu;
	uint64_t *batch[FREE_BATCH] = { };
	uint64_t a = ROUNDDOWN(iova, BLOCK_SIZE);
	size_t n = 0;
	size_t i = 0;

	while (a < end) {
		for (n = 0; a < end && n < FREE_BATCH; a += BLOCK_SIZE) {
			uint64_t *l2 = table_next(smmu, s->l1, a >> 30, false);
			uint64_t *l3 = NULL;
			uint64_t *e = NULL;

			if (!l2)
				continue;
			e = l2 + ((a >> 21) & (PTRS - 1));
			l3 = table_next(smmu, l2, (a >> 21) & (PTRS - 1),
					false);
			if (!l3)
				continue;
			for (i = 0; i < PTRS && !l3[i]; i++)
				;
			if (i < PTRS)
				continue;
			*e = 0;
			clean_pte(e);
			io_write64(cb_va(smmu, s->cb) + CB_TLBIIPAS2, a >> 12);
			batch[n++] = l3;
		}
		if (!n || tlb_sync(s))
			return;
		while (n--)
			table_free(smmu, batch[n]);
	}
}

/* The leaf descriptor that maps @iova, 0 if none; its size in @size */
static uint64_t lookup(struct qcom_smmu_stream *s, uint64_t iova, size_t *size)
{
	uint64_t *l2 = table_next(s->smmu, s->l1, iova >> 30, false);
	uint64_t *l3 = NULL;
	uint64_t e = 0;

	if (!l2)
		return 0;
	e = l2[(iova >> 21) & (PTRS - 1)];
	if ((e & S2_TYPE_MASK) == S2_BLOCK) {
		if (size)
			*size = BLOCK_SIZE;
		return e;
	}
	l3 = table_next(s->smmu, l2, (iova >> 21) & (PTRS - 1), false);
	if (!l3)
		return 0;
	if (size)
		*size = SMALL_PAGE_SIZE;
	return l3[(iova >> 12) & (PTRS - 1)];
}

/* Whether every 2 MiB block in [iova, end) lies wholly inside it */
static bool whole_blocks(struct qcom_smmu_stream *s, uint64_t iova,
			 uint64_t end)
{
	uint64_t a = 0;

	for (a = ROUNDDOWN(iova, BLOCK_SIZE); a < end; a += BLOCK_SIZE) {
		uint64_t *l2 = table_next(s->smmu, s->l1, a >> 30, false);

		if (l2 && (l2[(a >> 21) & (PTRS - 1)] & S2_TYPE_MASK) ==
		    S2_BLOCK && (a < iova || a + BLOCK_SIZE > end))
			return false;
	}
	return true;
}

static TEE_Result unmap_locked(struct qcom_smmu_stream *s, uint64_t iova,
			       uint64_t end)
{
	TEE_Result res = TEE_SUCCESS;
	uint64_t a = iova;
	size_t n = 0;

	while (a < end) {
		n = clear_leaf(s, a);
		a += n ? n : SMALL_PAGE_SIZE;
	}
	res = tlb_sync(s);
	/* A bank that may still use the tables keeps them */
	if (!res)
		free_empty(s, iova, end);

	return res;
}

static bool range_ok(uint64_t iova, paddr_t pa, size_t size)
{
	return size && !((iova | pa | size) & SMALL_PAGE_MASK) &&
	       iova + size > iova && iova + size <= BIT64(S2_IPA_BITS) &&
	       pa + size > pa && pa + size <= BIT64(S2_IPA_BITS);
}

TEE_Result qcom_smmu_map(struct qcom_smmu_stream *s, uint64_t iova,
			 paddr_t pa, size_t size, uint32_t prot)
{
	struct qcom_smmu *smmu = s->smmu;
	uint64_t attr = S2_AF | S2_NORMAL_WB | S2_SH_IS;
	uint64_t a = iova;
	uint64_t end = iova + size;
	TEE_Result res = TEE_SUCCESS;
	uint32_t exc = 0;

	if (!range_ok(iova, pa, size) ||
	    !(prot & (QCOM_SMMU_READ | QCOM_SMMU_WRITE)) ||
	    (prot & ~(QCOM_SMMU_READ | QCOM_SMMU_WRITE | QCOM_SMMU_DEVICE)))
		return TEE_ERROR_BAD_PARAMETERS;
	if (prot & QCOM_SMMU_DEVICE)
		attr = S2_AF | S2_DEVICE_NGNRE;
	if (prot & QCOM_SMMU_READ)
		attr |= S2_AP_R;
	if (prot & QCOM_SMMU_WRITE)
		attr |= S2_AP_W;

	exc = cpu_spin_lock_xsave(&smmu->lock);
	if (s->dead) {
		res = TEE_ERROR_BAD_STATE;
		goto out;
	}

	while (a < end) {
		uint64_t *l2 = table_next(smmu, s->l1, a >> 30, true);
		uint64_t *l3 = NULL;
		uint64_t *e = NULL;
		paddr_t p = pa + (a - iova);

		if (!l2) {
			res = TEE_ERROR_OUT_OF_MEMORY;
			break;
		}
		e = l2 + ((a >> 21) & (PTRS - 1));
		if (!((a | p) & (BLOCK_SIZE - 1)) && end - a >= BLOCK_SIZE &&
		    !*e) {
			*e = p | attr | S2_BLOCK;
			clean_pte(e);
			a += BLOCK_SIZE;
			continue;
		}
		l3 = table_next(smmu, l2, (a >> 21) & (PTRS - 1), true);
		if (!l3) {
			res = *e ? TEE_ERROR_BAD_PARAMETERS :
				   TEE_ERROR_OUT_OF_MEMORY;
			break;
		}
		e = l3 + ((a >> 12) & (PTRS - 1));
		if (*e) {
			res = TEE_ERROR_BAD_PARAMETERS;
			break;
		}
		*e = p | attr | S2_PAGE;
		clean_pte(e);
		a += SMALL_PAGE_SIZE;
	}
	/* Undo only what this call mapped */
	if (res && a > iova && unmap_locked(s, iova, a)) {
		s->dead = true;
		res = TEE_ERROR_TARGET_DEAD;
	}
out:
	cpu_spin_unlock_xrestore(&smmu->lock, exc);
	return res;
}

TEE_Result qcom_smmu_unmap(struct qcom_smmu_stream *s, uint64_t iova,
			   size_t size)
{
	struct qcom_smmu *smmu = s->smmu;
	TEE_Result res = TEE_SUCCESS;
	uint32_t exc = 0;

	if (!range_ok(iova, 0, size))
		return TEE_ERROR_BAD_PARAMETERS;

	exc = cpu_spin_lock_xsave(&smmu->lock);
	if (!lookup(s, iova, NULL)) {
		res = TEE_ERROR_ITEM_NOT_FOUND;
	} else if (!whole_blocks(s, iova, iova + size)) {
		/* Only part of a block: the whole block would stay mapped */
		res = TEE_ERROR_BAD_PARAMETERS;
	} else {
		res = unmap_locked(s, iova, iova + size);
		if (res)
			s->dead = true;
	}
	cpu_spin_unlock_xrestore(&smmu->lock, exc);

	return res;
}

TEE_Result qcom_smmu_verify(struct qcom_smmu_stream *s)
{
	struct qcom_smmu *smmu = s->smmu;
	TEE_Result res = TEE_SUCCESS;
	unsigned int n = 0;
	uint32_t exc = 0;
	uint32_t v = 0;

	exc = cpu_spin_lock_xsave(&smmu->lock);
	if (s->dead) {
		res = TEE_ERROR_BAD_STATE;
		goto out;
	}
	v = io_read32(smmu->gr0 + GR0_SCR0);
	if (v & SCR0_CLIENTPD) {
		/* Nothing translates yet: not a reason to give up the stream */
		res = TEE_ERROR_BAD_STATE;
		goto out;
	}
	for (n = 0; n < s->nr_smr; n++) {
		if (io_read32(smmu->gr0 + GR0_SMR(s->smr0 + n)) !=
		    (SMR_VALID | s->smr[n]) ||
		    io_read32(smmu->gr0 + GR0_S2CR(s->smr0 + n)) !=
		    SHIFT_U32(S2CR_TYPE_TRANS, S2CR_TYPE_SHIFT) + s->cb)
			s->dead = true;
	}
	if (io_read32(smmu->gr1 + GR1_CBAR(s->cb)) != s->vmid ||
	    io_read32(cb_va(smmu, s->cb) + CB_SCTLR) != BANK_SCTLR)
		s->dead = true;
	if (s->dead) {
		EMSG("qcom-smmu: CB %u: its entries changed, stream refused",
		     s->cb);
		res = TEE_ERROR_BAD_STATE;
	}
out:
	cpu_spin_unlock_xrestore(&smmu->lock, exc);
	return res;
}

static void park(struct qcom_smmu *smmu, struct qcom_smmu_stream *s)
{
	vaddr_t cbv = cb_va(smmu, s->cb);
	unsigned int n = 0;

	io_write32(cbv + CB_SCTLR, 0);
	/* The VMID lives in CBA2R when the normal world sets sCR0.VMID16EN */
	io_write32(smmu->gr1 + GR1_CBA2R(s->cb),
		   CBA2R_VA64 | SHIFT_U32(s->vmid, CBA2R_VMID16_SHIFT));
	io_write32(smmu->gr1 + GR1_CBAR(s->cb),
		   SHIFT_U32(CBAR_TYPE_S2, 16) | s->vmid);
	io_write64(cbv + CB_TTBR0, s->l1_pa);
	io_write32(cbv + CB_TCR, S2_VTCR);
	io_write32(cbv + CB_FSR, UINT32_MAX);
	/* The bank is set up before translation is turned on */
	dsb();
	io_write32(cbv + CB_SCTLR, BANK_SCTLR);

	/* Valid last: the stream reaches a configured bank only */
	for (n = 0; n < s->nr_smr; n++) {
		io_write32(smmu->gr0 + GR0_S2CR(s->smr0 + n),
			   SHIFT_U32(S2CR_TYPE_TRANS, S2CR_TYPE_SHIFT) + s->cb);
		io_write32(smmu->gr0 + GR0_SMR(s->smr0 + n),
			   SMR_VALID | s->smr[n]);
	}
}

TEE_Result qcom_smmu_probe(vaddr_t base, uint32_t vmid_first,
			   const struct qcom_smmu_stream_desc *desc, size_t nr,
			   size_t pool_pages, struct qcom_smmu **out)
{
	struct qcom_smmu *smmu = NULL;
	unsigned int nr_smr = 0;
	unsigned int nr_cb = 0;
	unsigned int numpage = 0;
	unsigned int need = 0;
	uint32_t idr0 = 0;
	uint32_t idr1 = 0;
	size_t i = 0;
	unsigned int n = 0;
	unsigned int g = 0;

	idr0 = io_read32(base + GR0_IDR0);
	idr1 = io_read32(base + GR0_IDR1);
	nr_smr = idr0 & IDR0_NUMSMRG;
	nr_cb = idr1 & IDR1_NUMCB;
	numpage = 1 << (((idr1 >> IDR1_NUMPAGENDXB_SHIFT) &
			 IDR1_NUMPAGENDXB_MASK) + 1);

	for (i = 0; i < nr; i++) {
		if (!desc[i].nr_smr || desc[i].nr_smr > QCOM_SMMU_MAX_SMR)
			return TEE_ERROR_BAD_PARAMETERS;
		for (n = 0; n < desc[i].nr_smr; n++)
			if (desc[i].smr[n] & ~SMR_MASK_ID)
				return TEE_ERROR_BAD_PARAMETERS;
		need += desc[i].nr_smr;
	}
	if ((idr1 & IDR1_PAGESIZE) || (idr0 & IDR0_EXIDS) || !nr ||
	    need >= nr_smr || nr + 2 > nr_cb || nr_cb > numpage ||
	    vmid_first + nr > 256 || !vmid_first || pool_pages < nr)
		return TEE_ERROR_BAD_PARAMETERS;

	/* Rule 1: the top groups. A valid one is someone else's */
	for (g = nr_smr - need; g < nr_smr; g++)
		if (io_read32(base + GR0_SMR(g)) & SMR_VALID) {
			EMSG("qcom-smmu: SMR %u already valid", g);
			return TEE_ERROR_BAD_STATE;
		}

	smmu = calloc(1, sizeof(*smmu));
	if (!smmu)
		return TEE_ERROR_OUT_OF_MEMORY;
	smmu->streams = calloc(nr, sizeof(*smmu->streams));
	smmu->pool_map = calloc(pool_pages, 1);
	smmu->pool = virt_page_alloc(pool_pages, MAF_ZERO_INIT);
	if (!smmu->streams || !smmu->pool_map || !smmu->pool)
		goto err;
	smmu->pool_pa = virt_to_phys((void *)smmu->pool);
	if (!smmu->pool_pa)
		goto err;
	smmu->pool_pages = pool_pages;
	smmu->pa = virt_to_phys((void *)base);
	smmu->smr_first = nr_smr - need;
	smmu->nr_smr = need;
	smmu->gr0 = base;
	smmu->gr1 = base + SMALL_PAGE_SIZE;
	smmu->cb0 = base + numpage * SMALL_PAGE_SIZE;
	smmu->nr_streams = nr;
	smmu->lock = SPINLOCK_UNLOCK;

	g = nr_smr - need;
	for (i = 0; i < nr; i++) {
		struct qcom_smmu_stream *s = smmu->streams + i;

		s->smmu = smmu;
		memcpy(s->smr, desc[i].smr, sizeof(s->smr));
		s->nr_smr = desc[i].nr_smr;
		s->tag = desc[i].tag;
		s->smr0 = g;
		g += s->nr_smr;
		s->cb = nr_cb - nr + i;
		s->vmid = vmid_first + i;
		s->l1 = table_alloc(smmu, &s->l1_pa);
		assert(s->l1);
		park(smmu, s);
		IMSG("qcom-smmu: SMR %u..%u -> CB %u VMID %#"PRIx32" parked",
		     s->smr0, s->smr0 + s->nr_smr - 1, s->cb, s->vmid);
	}

	*out = smmu;
	return TEE_SUCCESS;
err:
	free(smmu->streams);
	free(smmu->pool_map);
	free(smmu);
	return TEE_ERROR_OUT_OF_MEMORY;
}

struct qcom_smmu_stream *qcom_smmu_get_stream(struct qcom_smmu *smmu,
					      size_t idx)
{
	if (!smmu || idx >= smmu->nr_streams)
		return NULL;
	return smmu->streams + idx;
}

TEE_Result qcom_smmu_iova_to_phys(struct qcom_smmu_stream *s, uint64_t iova,
				  paddr_t *pa, uint32_t *prot)
{
	TEE_Result res = TEE_ERROR_ITEM_NOT_FOUND;
	size_t size = 0;
	uint32_t exc = 0;
	uint64_t e = 0;

	exc = cpu_spin_lock_xsave(&s->smmu->lock);
	e = lookup(s, iova, &size);
	if (e) {
		*pa = (e & S2_OA_MASK & ~(uint64_t)(size - 1)) |
		      (iova & (size - 1));
		*prot = 0;
		if (e & S2_AP_R)
			*prot |= QCOM_SMMU_READ;
		if (e & S2_AP_W)
			*prot |= QCOM_SMMU_WRITE;
		if ((e & S2_MEMATTR_MASK) == S2_DEVICE_NGNRE)
			*prot |= QCOM_SMMU_DEVICE;
		res = TEE_SUCCESS;
	}
	cpu_spin_unlock_xrestore(&s->smmu->lock, exc);

	return res;
}

void qcom_smmu_read_fault(struct qcom_smmu_stream *s, uint32_t *fsr,
			  uint64_t *far)
{
	vaddr_t cbv = cb_va(s->smmu, s->cb);
	uint32_t exc = cpu_spin_lock_xsave(&s->smmu->lock);

	*fsr = io_read32(cbv + CB_FSR) & CB_FSR_FAULT;
	*far = *fsr ? io_read64(cbv + CB_FAR) : 0;
	if (*fsr)
		io_write32(cbv + CB_FSR, *fsr);
	cpu_spin_unlock_xrestore(&s->smmu->lock, exc);
}

size_t qcom_smmu_pool_used(struct qcom_smmu *smmu)
{
	return smmu->pool_used;
}

TEE_Result qcom_smmu_rearm(struct qcom_smmu_stream *s, unsigned int *intact)
{
	struct qcom_smmu *smmu = s->smmu;
	TEE_Result res = TEE_SUCCESS;
	unsigned int n = 0;
	uint32_t exc = 0;

	*intact = 0;
	exc = cpu_spin_lock_xsave(&smmu->lock);
	if (io_read32(smmu->gr0 + GR0_SCR0) & SCR0_CLIENTPD) {
		res = TEE_ERROR_BAD_STATE;
		goto out;
	}
	for (n = 0; n < s->nr_smr; n++) {
		if (io_read32(smmu->gr0 + GR0_SMR(s->smr0 + n)) ==
		    (SMR_VALID | s->smr[n]) &&
		    io_read32(smmu->gr0 + GR0_S2CR(s->smr0 + n)) ==
		    SHIFT_U32(S2CR_TYPE_TRANS, S2CR_TYPE_SHIFT) + s->cb)
			(*intact)++;
		/* Unmatched while the bank is reprogrammed, never bypass */
		io_write32(smmu->gr0 + GR0_SMR(s->smr0 + n), 0);
	}
	park(smmu, s);
	s->dead = false;
out:
	cpu_spin_unlock_xrestore(&smmu->lock, exc);
	return res;
}

/*
 * Merge stream matches that catch exactly the same IDs together: two
 * matches with one mask whose IDs differ in one unmasked bit
 */
static size_t coalesce(uint32_t *smr, unsigned int *cb, size_t nr)
{
	bool merged = true;
	size_t i = 0;
	size_t j = 0;

	while (merged) {
		merged = false;
		for (i = 0; i < nr && !merged; i++) {
			for (j = i + 1; j < nr && !merged; j++) {
				uint32_t d = (smr[i] ^ smr[j]) & 0xffff;

				if ((smr[i] >> 16) != (smr[j] >> 16) ||
				    !d || !IS_POWER_OF_TWO(d) ||
				    (d & (smr[i] >> 16)))
					continue;
				smr[i] = SHIFT_U32((smr[i] >> 16) | d, 16) |
					 (smr[i] & 0xffff & ~d);
				smr[j] = smr[nr - 1];
				cb[j] = cb[nr - 1];
				nr--;
				merged = true;
			}
		}
	}

	return nr;
}

TEE_Result qcom_smmu_publish(struct qcom_smmu *smmu)
{
	if (nr_instances == MAX_INSTANCES)
		return TEE_ERROR_OUT_OF_MEMORY;
	instances[nr_instances++] = smmu;
	return TEE_SUCCESS;
}

TEE_Result qcom_smmu_slice_entry(struct qcom_smmu *smmu, uint32_t entry,
				 uint32_t out[4])
{
	uint32_t smr[MAX_SLICE_SMR] = { };
	unsigned int cb[ARRAY_SIZE(smr)] = { };
	unsigned int cb_first = 0;
	size_t nr = 0;
	size_t i = 0;
	unsigned int n = 0;

	cb_first = smmu->streams[0].cb;

	for (i = 0; i < smmu->nr_streams; i++)
		for (n = 0; n < smmu->streams[i].nr_smr; n++) {
			if (nr == ARRAY_SIZE(smr))
				return TEE_ERROR_OVERFLOW;
			smr[nr] = smmu->streams[i].smr[n];
			cb[nr++] = smmu->streams[i].cb;
		}
	nr = coalesce(smr, cb, nr);

	memset(out, 0, 4 * sizeof(uint32_t));
	if (entry == 0) {
		out[0] = smmu->pa;
		out[1] = (uint64_t)smmu->pa >> 32;
		out[2] = smmu->smr_first | SHIFT_U32(smmu->nr_smr, 16);
		out[3] = cb_first | SHIFT_U32(smmu->nr_streams, 16);
		return TEE_SUCCESS;
	}
	if (entry == 1) {
		out[0] = smmu->streams[0].vmid |
			 SHIFT_U32(smmu->nr_streams, 16);
		out[1] = nr;
		return TEE_SUCCESS;
	}
	if (entry - 2 >= nr)
		return TEE_ERROR_ITEM_NOT_FOUND;

	out[0] = smr[entry - 2];
	out[1] = cb[entry - 2];
	for (i = 0; i < smmu->nr_streams; i++)
		if (smmu->streams[i].cb == cb[entry - 2])
			out[2] = smmu->streams[i].tag;
	return TEE_SUCCESS;
}

TEE_Result optee_ffa_fw_smmu_info(uint32_t version, uint32_t smmu,
				  uint32_t entry, uint32_t out[4])
{
	if (version != OPTEE_FFA_FW_SMMU_INFO_V1)
		return TEE_ERROR_NOT_SUPPORTED;
	if (!nr_instances)
		return TEE_ERROR_NOT_SUPPORTED;
	if (smmu >= nr_instances)
		return TEE_ERROR_ITEM_NOT_FOUND;

	return qcom_smmu_slice_entry(instances[smmu], entry, out);
}

size_t __weak qcom_smmu_plat_fw_streams(paddr_t base __unused,
					struct qcom_smmu_stream_desc *d __unused,
					size_t max __unused)
{
	return 0;
}

void __weak qcom_smmu_plat_fw_claimed(paddr_t base __unused,
				      struct qcom_smmu *smmu __unused,
				      size_t first __unused)
{
}

void qcom_smmu_stream_layout(struct qcom_smmu_stream *s, unsigned int *smr0,
			     unsigned int *nr_smr, unsigned int *cb,
			     uint32_t *vmid)
{
	*smr0 = s->smr0;
	*nr_smr = s->nr_smr;
	*cb = s->cb;
	*vmid = s->vmid;
}
