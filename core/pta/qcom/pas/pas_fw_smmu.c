// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) 2026, Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <drivers/qcom/smmu.h>
#include <malloc.h>
#include <string.h>
#include <trace.h>
#include <util.h>

#include "pas_fw_smmu.h"
#include "pas_subsys.h"

/* Peripherals below 2 GiB, DDR above */
#define DEVICE_LIMIT	0x80000000UL

struct fw_map {
	uint64_t iova;
	size_t size;
};

struct fw_bank {
	struct qcom_smmu *smmu;
	struct qcom_smmu_stream *s;
	struct fw_map *maps;
	size_t nr_maps;
	size_t max_maps;
};

static const struct pas_fw_smmu_instance *instances;
static size_t nr_instances;
static struct fw_bank *banks[2];

static void lookup_platform(void)
{
	if (!instances)
		instances = pas_fw_smmu_platform(&nr_instances);
}

static bool find_stream(uint32_t pas_id, size_t *ii, size_t *si)
{
	size_t i = 0;
	size_t j = 0;

	/* Owned even if the SMMU driver never asked for the streams */
	lookup_platform();
	for (i = 0; i < nr_instances; i++)
		for (j = 0; j < instances[i].nr_streams; j++)
			if (instances[i].streams[j].pas_id == pas_id) {
				*ii = i;
				*si = j;
				return true;
			}

	return false;
}

bool pas_fw_smmu_owns(uint32_t pas_id)
{
	size_t i = 0;
	size_t j = 0;

	return find_stream(pas_id, &i, &j);
}

size_t qcom_smmu_plat_fw_streams(paddr_t base,
				 struct qcom_smmu_stream_desc *desc,
				 size_t max)
{
	const struct pas_fw_smmu_instance *pi = NULL;
	size_t i = 0;
	size_t n = 0;

	lookup_platform();
	for (i = 0; i < nr_instances; i++)
		if (instances[i].base == base)
			pi = instances + i;
	if (!pi || pi->nr_streams > max)
		return 0;

	for (i = 0; i < pi->nr_streams; i++) {
		memset(desc + i, 0, sizeof(desc[i]));
		for (n = 0; n < ARRAY_SIZE(pi->streams[i].smr) &&
		     n < QCOM_SMMU_MAX_SMR && pi->streams[i].smr[n]; n++)
			desc[i].smr[n] = pi->streams[i].smr[n];
		desc[i].nr_smr = n;
		desc[i].tag = pi->streams[i].pas_id;
	}

	return pi->nr_streams;
}

void qcom_smmu_plat_fw_claimed(paddr_t base, struct qcom_smmu *smmu,
			       size_t first)
{
	size_t i = 0;
	size_t j = 0;

	for (i = 0; i < nr_instances && i < ARRAY_SIZE(banks); i++) {
		if (instances[i].base != base)
			continue;
		banks[i] = calloc(instances[i].nr_streams, sizeof(*banks[i]));
		if (!banks[i]) {
			EMSG("fw-smmu: no memory for the banks");
			return;
		}
		for (j = 0; j < instances[i].nr_streams; j++) {
			banks[i][j].smmu = smmu;
			banks[i][j].s = qcom_smmu_get_stream(smmu, first + j);
		}
	}
}

static bool in_carveout(const struct pas_fw_smmu_stream *s, paddr_t pa,
			size_t size)
{
	paddr_t end = 0;
	size_t i = 0;

	if (!size || ADD_OVERFLOW(pa, size, &end))
		return false;
	for (i = 0; i < ARRAY_SIZE(s->carveouts) && s->carveouts[i].size;
	     i++)
		if (pa >= s->carveouts[i].pa &&
		    end <= s->carveouts[i].pa + s->carveouts[i].size)
			return true;

	return false;
}

static TEE_Result check_fw(const struct pas_fw_smmu_stream *s, uint32_t id)
{
	paddr_t base = 0;
	size_t size = 0;
	TEE_Result res = qcom_pas_get_fw(id, &base, &size);

	/* The core image is not marked loaded before its own start */
	if (res == TEE_ERROR_BAD_STATE && id == s->pas_id) {
		struct qcom_pas_subsys *ss = qcom_pas_lookup(id);

		if (!ss)
			return TEE_ERROR_NOT_SUPPORTED;
		base = ss->data.fw_base;
		size = ss->data.fw_size;
		res = TEE_SUCCESS;
	}
	if (res)
		return res;

	if (!in_carveout(s, base, size)) {
		EMSG("fw-smmu: PAS %#"PRIx32" firmware %#"PRIxPA" + %#zx outside its carveouts",
		     id, base, size);
		return TEE_ERROR_ACCESS_DENIED;
	}

	return TEE_SUCCESS;
}

static TEE_Result map(struct fw_bank *b, uint64_t iova, paddr_t pa,
		      size_t size, uint32_t prot)
{
	TEE_Result res = TEE_SUCCESS;

	if (b->nr_maps == b->max_maps)
		return TEE_ERROR_OUT_OF_MEMORY;
	res = qcom_smmu_map(b->s, iova, pa, size, prot);
	if (!res)
		b->maps[b->nr_maps++] = (struct fw_map){ iova, size };

	return res;
}

/* Whatever is unmapped no longer reaches memory; a failure kills the bank */
static void unmap_all(struct fw_bank *b)
{
	TEE_Result res = TEE_SUCCESS;

	while (b->nr_maps) {
		b->nr_maps--;
		res = qcom_smmu_unmap(b->s, b->maps[b->nr_maps].iova,
				      b->maps[b->nr_maps].size);
		if (res)
			EMSG("fw-smmu: unmap %#"PRIx64" + %#zx: %#"PRIx32,
			     b->maps[b->nr_maps].iova,
			     b->maps[b->nr_maps].size, res);
	}
}

static TEE_Result map_rsc(struct fw_bank *b, uint32_t pas_id)
{
	struct qcom_pas_subsys *ss = qcom_pas_lookup(pas_id);
	TEE_Result res = TEE_SUCCESS;
	size_t i = 0;

	if (!ss || !ss->ops->devmem)
		return TEE_ERROR_NOT_SUPPORTED;

	for (i = 0; i < ss->ops->devmem_num; i++) {
		const struct fw_rsc_devmem *d = ss->ops->devmem + i;
		uint32_t prot = 0;

		if (d->da != d->pa)
			return TEE_ERROR_BAD_PARAMETERS;
		if (d->flags & IOMMU_READ)
			prot |= QCOM_SMMU_READ;
		if (d->flags & IOMMU_WRITE)
			prot |= QCOM_SMMU_WRITE;
		if (d->pa < DEVICE_LIMIT)
			prot |= QCOM_SMMU_DEVICE;
		res = map(b, d->da, d->pa, d->len, prot);
		if (res) {
			EMSG("fw-smmu: window %s %#"PRIx32" + %#"PRIx32": %#"PRIx32,
			     d->name, d->pa, d->len, res);
			return res;
		}
	}

	return TEE_SUCCESS;
}

static TEE_Result build_s2(const struct pas_fw_smmu_stream *s,
			   struct fw_bank *b)
{
	const uint32_t rw = QCOM_SMMU_READ | QCOM_SMMU_WRITE;
	struct qcom_pas_subsys *ss = qcom_pas_lookup(s->pas_id);
	TEE_Result res = TEE_SUCCESS;
	size_t need = ARRAY_SIZE(s->carveouts);
	size_t i = 0;

	res = check_fw(s, s->pas_id);
	if (!res && s->dtb_pas_id)
		res = check_fw(s, s->dtb_pas_id);
	if (res)
		return res;

	if (s->use_rsc && ss && ss->ops->devmem)
		need += ss->ops->devmem_num;
	if (need > b->max_maps) {
		free(b->maps);
		b->maps = calloc(need, sizeof(*b->maps));
		b->max_maps = b->maps ? need : 0;
		if (!b->maps)
			return TEE_ERROR_OUT_OF_MEMORY;
	}

	if (s->fw_iova != UINT64_MAX)
		return map(b, s->fw_iova, s->carveouts[0].pa,
			   s->carveouts[0].size, rw);

	for (i = 0; !res && i < ARRAY_SIZE(s->carveouts) &&
	     s->carveouts[i].size; i++)
		res = map(b, s->carveouts[i].pa, s->carveouts[i].pa,
			  s->carveouts[i].size, rw);

	if (!res && s->use_rsc)
		res = map_rsc(b, s->pas_id);

	return res;
}

static struct fw_bank *bank_of(uint32_t pas_id,
			       const struct pas_fw_smmu_stream **s)
{
	size_t ii = 0;
	size_t si = 0;

	if (!find_stream(pas_id, &ii, &si))
		return NULL;
	*s = instances[ii].streams + si;
	if (ii >= ARRAY_SIZE(banks) || !banks[ii])
		return NULL;

	return banks[ii] + si;
}

TEE_Result pas_fw_smmu_start(uint32_t pas_id)
{
	const struct pas_fw_smmu_stream *s = NULL;
	struct fw_bank *b = NULL;
	TEE_Result res = TEE_SUCCESS;
	unsigned int intact = 0;
	unsigned int nr_smr = 0;
	unsigned int smr0 = 0;
	unsigned int cb = 0;
	uint32_t vmid = 0;

	if (!pas_fw_smmu_owns(pas_id))
		return TEE_SUCCESS;
	b = bank_of(pas_id, &s);
	if (!b || !b->s) {
		EMSG("fw-smmu: PAS %#"PRIx32": stream not claimed", pas_id);
		return TEE_ERROR_BAD_STATE;
	}

	unmap_all(b);
	res = qcom_smmu_rearm(b->s, &intact);
	if (res) {
		EMSG("fw-smmu: PAS %#"PRIx32": SMMU in global bypass", pas_id);
		return res;
	}

	res = build_s2(s, b);
	if (res) {
		EMSG("fw-smmu: PAS %#"PRIx32" stage 2: %#"PRIx32, pas_id, res);
		unmap_all(b);
		return res;
	}

	qcom_smmu_stream_layout(b->s, &smr0, &nr_smr, &cb, &vmid);
	IMSG("fw-smmu: PAS %#"PRIx32": SMR %u..%u -> CB %u VMID %#"PRIx32
	     ", %zu ranges, %u/%u SMRs were intact, %zu table pages in use",
	     pas_id, smr0, smr0 + nr_smr - 1, cb, vmid, b->nr_maps, intact,
	     nr_smr, qcom_smmu_pool_used(b->smmu));

	return TEE_SUCCESS;
}

static void stop(uint32_t pas_id, bool force)
{
	const struct pas_fw_smmu_stream *s = NULL;
	struct fw_bank *b = bank_of(pas_id, &s);

	if (!b || !b->s || !b->nr_maps || (s->keep_after_stop && !force))
		return;

	unmap_all(b);
	IMSG("fw-smmu: PAS %#"PRIx32": stage 2 emptied", pas_id);
}

void pas_fw_smmu_stop(uint32_t pas_id)
{
	stop(pas_id, false);
}

void pas_fw_smmu_abort(uint32_t pas_id)
{
	stop(pas_id, true);
}
