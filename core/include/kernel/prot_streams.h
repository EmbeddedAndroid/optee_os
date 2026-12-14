/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */
#ifndef __KERNEL_PROT_STREAMS_H
#define __KERNEL_PROT_STREAMS_H

#include <stdbool.h>
#include <stdint.h>
#include <tee_api_types.h>
#include <types_ext.h>
#include <util.h>

/*
 * IOMMU streams the secure world owns and the normal world must never
 * program or translate. Drivers add them while OP-TEE boots; the list is
 * frozen at boot_final and then reported to the normal world by the
 * protected streams logical partition, so that a hypervisor or kernel
 * does not need to carry the list in its own device tree.
 *
 * The partition answers FFA_MSG_SEND_DIRECT_REQ, found by its UUID with
 * FFA_PARTITION_INFO_GET or FFA_PARTITION_INFO_GET_REGS. w3 holds the
 * message, w4 to w7 its arguments; unused request registers must be
 * zero, and so must the upper halves of x1 to x7 in a 64-bit request.
 * x8 to x17 of the response are zero.
 *
 * PROT_STREAMS_VERSION
 * Request:  w3 0
 * Response: w3 status, w4 major << 16 | minor (1.0), w5 number of streams
 *
 * PROT_STREAMS_GET
 * Request:  w3 1, w4 index
 * Response: w3 status, w4/w5 IOMMU register base bits 31:0/63:32,
 *           w6 stream ID, w7 mask in bits 15:0 and flags in bits 23:16
 *
 * The mask has the meaning of an SMMUv2 stream match register mask (a
 * set bit is ignored when IDs are compared), 0 for an exact ID. Flags:
 * bit 16 the stream of firmware the secure world runs, bit 17 the content
 * protection stream of a device. Status is an FF-A error code: 0, or
 * FFA_NOT_SUPPORTED for an unknown message, FFA_INVALID_PARAMETERS when
 * an unused register is not zero, FFA_DENIED until the list is final,
 * FFA_NO_DATA past the last stream.
 */
#define PROT_STREAMS_UUID \
	{ 0x4b6be46b, 0x7b4d9a62, 0x1d084495, 0xfaaf34c9 }

#define PROT_STREAMS_VERSION		0
#define PROT_STREAMS_GET		1

#define PROT_STREAMS_VERSION_1_0	0x00010000

#define PROT_STREAM_FIRMWARE		BIT32(0)
#define PROT_STREAM_DEVICE		BIT32(1)

struct prot_stream {
	paddr_t iommu_base;
	uint32_t sid;
	uint16_t mask;
	uint32_t flags;
};

#ifdef CFG_PROT_STREAMS
/*
 * Report the stream @sid, with @mask, of the IOMMU at @iommu_base as
 * owned by the secure world. @flags is exactly one of
 * PROT_STREAM_FIRMWARE and PROT_STREAM_DEVICE. Refused once the list is
 * frozen (TEE_ERROR_BAD_STATE) and for a stream that overlaps one already
 * reported on the same IOMMU (TEE_ERROR_ACCESS_CONFLICT).
 */
TEE_Result prot_stream_add(paddr_t iommu_base, uint32_t sid, uint16_t mask,
			   uint32_t flags);

/* Whether the list is final: before that it has no entries to read */
bool prot_streams_frozen(void);

size_t prot_stream_count(void);

/* Stream @idx of the frozen list, TEE_ERROR_ITEM_NOT_FOUND past the end */
TEE_Result prot_stream_get(size_t idx, struct prot_stream *ps);
#else
/* Nobody to report to: a stream that cannot be reported is not handed out */
static inline TEE_Result prot_stream_add(paddr_t iommu_base __unused,
					 uint32_t sid __unused,
					 uint16_t mask __unused,
					 uint32_t flags __unused)
{
	return TEE_ERROR_NOT_SUPPORTED;
}
#endif

#endif /* __KERNEL_PROT_STREAMS_H */
