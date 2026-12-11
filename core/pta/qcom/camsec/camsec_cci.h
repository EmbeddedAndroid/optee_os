/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */
#ifndef __CAMSEC_CCI_H
#define __CAMSEC_CCI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <pta_qcom_camsec.h>
#include <tee_api_types.h>

#define CAMSEC_MAX_CCI		2

struct camsec_cci_hw {
	unsigned int ncci;
	uint64_t base[CAMSEC_MAX_CCI];
	uint32_t (*rd)(void *ctx, uint64_t pa);
	void (*wr)(void *ctx, uint64_t pa, uint32_t val);
	/* Whether CCI instance cci answers register accesses now */
	bool (*powered)(void *ctx, unsigned int cci);
	void *ctx;
};

bool camsec_cci_reg_ok(uint32_t off, bool write);
TEE_Result camsec_cci_io(const struct camsec_cci_hw *hw, uint64_t base,
			 struct pta_qcom_camsec_cci_op *op, size_t nop);

#endif /* __CAMSEC_CCI_H */
