// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * CCI register access for the camera driver while the CCI is kept from
 * the normal world: only the registers the driver programs, and only
 * while the CCI is clocked.
 */

#include <pta_qcom_camsec.h>
#include <tee_api_defines.h>

#include "camsec_cci.h"

/*
 * Reads: top (version, reset, queue start, CID sync timers, halt), the
 * two masters' bus and read registers, their two queues each, and the
 * interrupt block. Writes: the registers the driver writes among them.
 */
bool camsec_cci_reg_ok(uint32_t off, bool write)
{
	uint32_t q = off & 0xff;

	if (off & 3)
		return false;
	if (write) {
		if (off == 0x4 || off == 0x8 || off == 0x34 ||
		    (off >= 0x10 && off <= 0x30))
			return true;
		if ((off >= 0x100 && off <= 0x110) ||
		    (off >= 0x200 && off <= 0x210) ||
		    off == 0x120 || off == 0x220)
			return true;
		if (off >= 0x300 && off < 0x700)
			return q == 0x0 || q == 0x10;
		return off == 0xc00 || off == 0xc04 || off == 0xc08 ||
		       off == 0xc10 || off == 0xc14;
	}
	if (off <= 0x34)
		return true;
	if ((off >= 0x100 && off <= 0x120) || (off >= 0x200 && off <= 0x220))
		return true;
	if (off >= 0x300 && off < 0x700 && q <= 0x18)
		return true;
	return off >= 0xc00 && off <= 0xc18;
}

TEE_Result camsec_cci_io(const struct camsec_cci_hw *hw, uint64_t base,
			 struct pta_qcom_camsec_cci_op *op, size_t nop)
{
	unsigned int cci = 0;
	size_t i = 0;

	while (cci < hw->ncci && hw->base[cci] != base)
		cci++;
	if (cci == hw->ncci)
		return TEE_ERROR_ITEM_NOT_FOUND;
	if (!nop || nop > PTA_QCOM_CAMSEC_CCI_MAX_OPS)
		return TEE_ERROR_BAD_PARAMETERS;
	/* All or nothing: a refused access leaves the CCI untouched */
	for (i = 0; i < nop; i++) {
		if (op[i].pad ||
		    (op[i].op != PTA_QCOM_CAMSEC_CCI_READ &&
		     op[i].op != PTA_QCOM_CAMSEC_CCI_WRITE) ||
		    !camsec_cci_reg_ok(op[i].off,
				       op[i].op == PTA_QCOM_CAMSEC_CCI_WRITE))
			return TEE_ERROR_BAD_PARAMETERS;
	}
	if (!hw->powered(hw->ctx, cci))
		return TEE_ERROR_BAD_STATE;
	for (i = 0; i < nop; i++) {
		if (op[i].op == PTA_QCOM_CAMSEC_CCI_WRITE)
			hw->wr(hw->ctx, base + op[i].off, op[i].val);
		else
			op[i].val = hw->rd(hw->ctx, base + op[i].off);
	}
	return TEE_SUCCESS;
}
