// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <assert.h>
#include <kernel/spinlock.h>
#include <mm/protmem_lend.h>
#include <trace.h>
#include <util.h>

/* Called with the ABI's own spinlocks held: no allocation */
#define MAX_RANGES	32

struct lent_range {
	paddr_t pa;
	size_t size;
	enum mobj_use_case use_case;
	unsigned int pins;
	bool retiring;
};

static struct lent_range ranges[MAX_RANGES];
static unsigned int lock = SPINLOCK_UNLOCK;

static struct lent_range *find(paddr_t pa, size_t size)
{
	size_t i = 0;

	for (i = 0; i < ARRAY_SIZE(ranges); i++)
		if (ranges[i].size && ranges[i].pa == pa &&
		    ranges[i].size == size)
			return ranges + i;
	return NULL;
}

static struct lent_range *find_inside(paddr_t pa, size_t size)
{
	size_t i = 0;

	for (i = 0; i < ARRAY_SIZE(ranges); i++)
		if (ranges[i].size && pa >= ranges[i].pa && size &&
		    pa + size > pa &&
		    pa + size <= ranges[i].pa + ranges[i].size)
			return ranges + i;
	return NULL;
}

TEE_Result protmem_lend_add(enum mobj_use_case use_case, paddr_t pa,
			    size_t size)
{
	uint32_t exc = 0;
	size_t i = 0;

	if (!size || pa + size < pa)
		return TEE_ERROR_BAD_PARAMETERS;
	exc = cpu_spin_lock_xsave(&lock);
	/* A page lent twice would be cleared and given back with the first */
	for (i = 0; i < ARRAY_SIZE(ranges); i++) {
		if (ranges[i].size && pa < ranges[i].pa + ranges[i].size &&
		    ranges[i].pa < pa + size) {
			cpu_spin_unlock_xrestore(&lock, exc);
			EMSG("protmem: %#"PRIxPA" + %#zx overlaps a lent range",
			     pa, size);
			return TEE_ERROR_BAD_STATE;
		}
	}
	for (i = 0; i < ARRAY_SIZE(ranges); i++) {
		if (!ranges[i].size) {
			ranges[i] = (struct lent_range){
				.pa = pa, .size = size, .use_case = use_case,
				.retiring = true,
			};
			break;
		}
	}
	cpu_spin_unlock_xrestore(&lock, exc);
	if (i == ARRAY_SIZE(ranges)) {
		EMSG("protmem: %#"PRIxPA" + %#zx refused, record full",
		     pa, size);
		return TEE_ERROR_OUT_OF_MEMORY;
	}
	return TEE_SUCCESS;
}

void protmem_lend_commit(paddr_t pa, size_t size)
{
	uint32_t exc = cpu_spin_lock_xsave(&lock);
	struct lent_range *r = find(pa, size);

	if (r)
		r->retiring = false;
	cpu_spin_unlock_xrestore(&lock, exc);
}

TEE_Result protmem_lend_retire(paddr_t pa, size_t size)
{
	uint32_t exc = cpu_spin_lock_xsave(&lock);
	struct lent_range *r = find(pa, size);
	TEE_Result res = TEE_SUCCESS;

	if (r && r->pins)
		res = TEE_ERROR_BUSY;
	else if (r)
		r->retiring = true;
	cpu_spin_unlock_xrestore(&lock, exc);

	if (res)
		DMSG("protmem: %#"PRIxPA" + %#zx pinned by %u grants",
		     pa, size, r->pins);
	return res;
}

void protmem_lend_remove(paddr_t pa, size_t size)
{
	uint32_t exc = cpu_spin_lock_xsave(&lock);
	struct lent_range *r = find(pa, size);

	if (r) {
		assert(!r->pins);
		*r = (struct lent_range){ };
	}
	cpu_spin_unlock_xrestore(&lock, exc);
}

TEE_Result protmem_lend_pin(paddr_t pa, size_t size,
			    enum mobj_use_case *use_case)
{
	uint32_t exc = cpu_spin_lock_xsave(&lock);
	struct lent_range *r = find_inside(pa, size);
	TEE_Result res = TEE_ERROR_ITEM_NOT_FOUND;

	if (r && !r->retiring) {
		r->pins++;
		*use_case = r->use_case;
		res = TEE_SUCCESS;
	}
	cpu_spin_unlock_xrestore(&lock, exc);

	return res;
}

void protmem_lend_unpin(paddr_t pa, size_t size)
{
	uint32_t exc = cpu_spin_lock_xsave(&lock);
	struct lent_range *r = find_inside(pa, size);

	assert(r && r->pins);
	r->pins--;
	cpu_spin_unlock_xrestore(&lock, exc);
}
