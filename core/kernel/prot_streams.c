// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <initcall.h>
#include <kernel/prot_streams.h>
#include <trace.h>

static struct prot_stream streams[CFG_PROT_STREAMS_MAX] __nex_bss;
static size_t nr_streams __nex_bss;
static bool frozen __nex_bss;

static bool overlaps(const struct prot_stream *a, paddr_t base, uint32_t sid,
		     uint16_t mask)
{
	uint32_t ignore = a->mask | mask;

	return a->iommu_base == base && !((a->sid ^ sid) & ~ignore);
}

TEE_Result prot_stream_add(paddr_t iommu_base, uint32_t sid, uint16_t mask,
			   uint32_t flags)
{
	size_t i = 0;

	if (frozen)
		return TEE_ERROR_BAD_STATE;
	if (flags != PROT_STREAM_FIRMWARE && flags != PROT_STREAM_DEVICE)
		return TEE_ERROR_BAD_PARAMETERS;

	for (i = 0; i < nr_streams; i++) {
		if (overlaps(streams + i, iommu_base, sid, mask)) {
			EMSG("Stream %#x/%#x overlaps %#x/%#x on %#"PRIxPA,
			     sid, mask, streams[i].sid, streams[i].mask,
			     iommu_base);
			return TEE_ERROR_ACCESS_CONFLICT;
		}
	}
	if (nr_streams == ARRAY_SIZE(streams))
		return TEE_ERROR_OUT_OF_MEMORY;

	streams[nr_streams++] = (struct prot_stream){
		.iommu_base = iommu_base,
		.sid = sid,
		.mask = mask,
		.flags = flags,
	};
	DMSG("Protected stream %#x/%#x on %#"PRIxPA" flags %#x",
	     sid, mask, iommu_base, flags);

	return TEE_SUCCESS;
}

bool prot_streams_frozen(void)
{
	return frozen;
}

size_t prot_stream_count(void)
{
	return frozen ? nr_streams : 0;
}

TEE_Result prot_stream_get(size_t idx, struct prot_stream *ps)
{
	if (!frozen || idx >= nr_streams)
		return TEE_ERROR_ITEM_NOT_FOUND;

	*ps = streams[idx];

	return TEE_SUCCESS;
}

static TEE_Result prot_streams_freeze(void)
{
	frozen = true;
	IMSG("%zu protected streams", nr_streams);

	return TEE_SUCCESS;
}

boot_final(prot_streams_freeze);
