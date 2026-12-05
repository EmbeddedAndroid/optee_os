/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */
#ifndef __MM_PROTMEM_LEND_H
#define __MM_PROTMEM_LEND_H

#include <mm/mobj.h>
#include <tee_api_types.h>
#include <types_ext.h>

/*
 * The protected memory the normal world lent, by range and use case, so
 * that a range can be pinned while a device reaches it: the normal world
 * cannot reclaim a pinned range. Kept by the lend and reclaim paths of
 * both ABIs.
 */
#ifdef CFG_CORE_DYN_PROTMEM
/*
 * Record a range before it is protected for @use_case;
 * TEE_ERROR_OUT_OF_MEMORY when the record is full. It takes no pin until
 * protmem_lend_commit(), once the protection is in place.
 */
TEE_Result protmem_lend_add(enum mobj_use_case use_case, paddr_t pa,
			    size_t size);
void protmem_lend_commit(paddr_t pa, size_t size);
/*
 * Start the reclaim of a range: TEE_ERROR_BUSY while it is pinned, else
 * no new pin is taken on it
 */
TEE_Result protmem_lend_retire(paddr_t pa, size_t size);
/* Forget a range once it is no longer protected */
void protmem_lend_remove(paddr_t pa, size_t size);
/*
 * Pin [@pa, @pa + @size) if it lies in one lent range that is not being
 * reclaimed, and return that range's use case
 */
TEE_Result protmem_lend_pin(paddr_t pa, size_t size,
			    enum mobj_use_case *use_case);
void protmem_lend_unpin(paddr_t pa, size_t size);
#else
static inline TEE_Result
protmem_lend_add(enum mobj_use_case use_case __unused, paddr_t pa __unused,
		 size_t size __unused)
{
	return TEE_SUCCESS;
}

static inline void protmem_lend_commit(paddr_t pa __unused,
				       size_t size __unused)
{
}

static inline TEE_Result protmem_lend_retire(paddr_t pa __unused,
					     size_t size __unused)
{
	return TEE_SUCCESS;
}

static inline void protmem_lend_remove(paddr_t pa __unused,
				       size_t size __unused)
{
}

static inline TEE_Result
protmem_lend_pin(paddr_t pa __unused, size_t size __unused,
		 enum mobj_use_case *use_case __unused)
{
	return TEE_ERROR_ITEM_NOT_FOUND;
}

static inline void protmem_lend_unpin(paddr_t pa __unused,
				      size_t size __unused)
{
}
#endif

#endif /* __MM_PROTMEM_LEND_H */
