/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */
#ifndef __DRIVERS_QCOM_SMMU_H
#define __DRIVERS_QCOM_SMMU_H

#include <stdbool.h>
#include <stdint.h>
#include <tee_api_types.h>
#include <types_ext.h>

/*
 * Streams of an Arm MMU-500 that the secure world owns: firmware streams
 * and the secure streams of devices. The SMMU stays the normal world's
 * (its hypervisor's); this driver writes only the top stream match groups
 * and the top context banks, through the non-secure programming
 * interface, and never sCR0, the ID registers or any other entry.
 *
 * Partition rule, shared with the pKVM driver of the SMMU:
 * 1. the secure world's groups are the top S groups and its banks the top
 *    B banks, both contiguous;
 * 2. all of them are programmed before the normal world runs and are
 *    never rebound;
 * 3. every such stream is marked "iommu-protected" in the kernel's DT;
 * 4. each bank is stage 2 only with a VMID of its own, from the top of
 *    the 8-bit space;
 * 5. nothing else in the SMMU is written.
 */

#define QCOM_SMMU_MAX_SMR	4

#define QCOM_SMMU_READ		BIT32(0)
#define QCOM_SMMU_WRITE		BIT32(1)
/* Device-nGnRE instead of Normal write-back: register windows */
#define QCOM_SMMU_DEVICE	BIT32(2)

struct qcom_smmu;
struct qcom_smmu_stream;

/*
 * One bank: its stream matches, mask << 16 | ID, and the owner's tag,
 * reported in OPTEE_FFA_FW_SMMU_INFO (the PAS ID of a firmware stream)
 */
struct qcom_smmu_stream_desc {
	uint32_t smr[QCOM_SMMU_MAX_SMR];
	unsigned int nr_smr;
	uint32_t tag;
};

/*
 * Claim the top groups and banks of the SMMU whose registers are mapped at
 * @base for the @nr streams of @desc, bank i with VMID @vmid_first + i, and
 * park each stream on its bank with an empty stage 2: its transactions
 * fault in the bank, without an interrupt. @pool_pages bound the table
 * memory of all banks.
 */
TEE_Result qcom_smmu_probe(vaddr_t base, uint32_t vmid_first,
			   const struct qcom_smmu_stream_desc *desc, size_t nr,
			   size_t pool_pages, struct qcom_smmu **smmu);

struct qcom_smmu_stream *qcom_smmu_get_stream(struct qcom_smmu *smmu,
					      size_t idx);

/*
 * Map @size bytes of memory at @pa for the stream at device address @iova,
 * with QCOM_SMMU_READ and/or QCOM_SMMU_WRITE. Nothing is mapped on error.
 */
TEE_Result qcom_smmu_map(struct qcom_smmu_stream *s, uint64_t iova,
			 paddr_t pa, size_t size, uint32_t prot);

/*
 * Undo a map of that range: once this returns the stream no longer
 * reaches it. TEE_ERROR_ITEM_NOT_FOUND if @iova is not mapped.
 */
TEE_Result qcom_smmu_unmap(struct qcom_smmu_stream *s, uint64_t iova,
			   size_t size);

/*
 * Check that the stream's group and bank still hold what was programmed
 * and that the SMMU translates (sCR0.CLIENTPD clear). On a mismatch the
 * stream is dead: every later map is refused.
 */
TEE_Result qcom_smmu_verify(struct qcom_smmu_stream *s);

/* What the stream's bank maps @iova to, QCOM_SMMU_DEVICE included */
TEE_Result qcom_smmu_iova_to_phys(struct qcom_smmu_stream *s, uint64_t iova,
				  paddr_t *pa, uint32_t *prot);

/*
 * The fault the stream's bank holds, if any (@fsr 0: none), cleared.
 * The bank aborts faulting transactions without an interrupt.
 */
void qcom_smmu_read_fault(struct qcom_smmu_stream *s, uint32_t *fsr,
			  uint64_t *far);

/*
 * Program the stream's groups and bank again, keeping its stage 2, for a
 * stream whose owner reprograms it each time the device starts: without
 * a hypervisor the host SMMU driver takes the valid groups it finds at
 * probe over (as bypass). @intact: how many groups still held what was
 * programmed. TEE_ERROR_BAD_STATE while the SMMU is in global bypass.
 */
TEE_Result qcom_smmu_rearm(struct qcom_smmu_stream *s, unsigned int *intact);

/*
 * Report the slice of @smmu to the hypervisor: OPTEE_FFA_FW_SMMU_INFO
 * answers for the published SMMUs, in the order they were published.
 */
TEE_Result qcom_smmu_publish(struct qcom_smmu *smmu);

/*
 * Entry @entry of the OPTEE_FFA_FW_SMMU_INFO answer for @smmu: the groups,
 * banks and VMIDs it claimed, and its streams as the fewest stream matches
 * that catch exactly the claimed stream IDs (two matches that differ in
 * one ID bit become one with that bit masked).
 */
TEE_Result qcom_smmu_slice_entry(struct qcom_smmu *smmu, uint32_t entry,
				 uint32_t out[4]);

/*
 * Streams other secure drivers own on the SMMU at physical address @base,
 * claimed directly above the device streams (in @desc, at most @max).
 * Weak, none by default.
 */
size_t qcom_smmu_plat_fw_streams(paddr_t base,
				 struct qcom_smmu_stream_desc *desc,
				 size_t max);

/* Their streams once claimed: qcom_smmu_get_stream(@smmu, @first + i) */
void qcom_smmu_plat_fw_claimed(paddr_t base, struct qcom_smmu *smmu,
			       size_t first);

/* Where the stream was claimed, for the log */
void qcom_smmu_stream_layout(struct qcom_smmu_stream *s, unsigned int *smr0,
			     unsigned int *nr_smr, unsigned int *cb,
			     uint32_t *vmid);

/*
 * Claim the streams of the SMMU at @pa that the embedded DT marks
 * qcom,late-claim, or program them again once claimed. Called with that
 * SMMU powered.
 */
TEE_Result qcom_smmu_devperm_late_claim(paddr_t pa);

/* Table pages in use, for tests */
size_t qcom_smmu_pool_used(struct qcom_smmu *smmu);

#endif /* __DRIVERS_QCOM_SMMU_H */
