// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <ffa.h>
#include <initcall.h>
#include <kernel/prot_streams.h>
#include <kernel/thread_spmc.h>
#include <sm/optee_smc.h>
#include <string.h>

/* A 32-bit register: the upper half MBZ in a 64-bit request */
static bool reg32(struct thread_smc_1_2_regs *args, uint64_t r, uint32_t *v)
{
	*v = low32_from_64(r);

	return !OPTEE_SMC_IS_64(args->a0) || !high32_from_64(r);
}

static int32_t prot_streams_get(uint32_t idx, uint32_t out[4])
{
	struct prot_stream ps = { };

	if (prot_stream_get(idx, &ps))
		return FFA_NO_DATA;

	out[0] = low32_from_64(ps.iommu_base);
	out[1] = high32_from_64(ps.iommu_base);
	out[2] = ps.sid;
	out[3] = ps.mask | SHIFT_U32(ps.flags, 16);

	return 0;
}

static int32_t prot_streams_msg(struct thread_smc_1_2_regs *args,
				uint32_t out[4])
{
	const uint64_t r[] = { args->a3, args->a4, args->a5, args->a6,
			       args->a7 };
	uint32_t w[ARRAY_SIZE(r)] = { };
	unsigned int i = 0;

	for (i = 0; i < ARRAY_SIZE(r); i++)
		if (!reg32(args, r[i], w + i))
			return FFA_INVALID_PARAMETERS;
	if (w[0] != PROT_STREAMS_VERSION && w[0] != PROT_STREAMS_GET)
		return FFA_NOT_SUPPORTED;
	if ((w[0] == PROT_STREAMS_VERSION && w[1]) || w[2] || w[3] || w[4])
		return FFA_INVALID_PARAMETERS;
	if (!prot_streams_frozen())
		return FFA_DENIED;

	if (w[0] == PROT_STREAMS_GET)
		return prot_streams_get(w[1], out);

	out[0] = PROT_STREAMS_VERSION_1_0;
	out[1] = prot_stream_count();

	return 0;
}

/*
 * FFA_MSG_SEND_DIRECT_REQ from any endpoint, answered in the width of the
 * request. FFA_MSG_SEND_DIRECT_REQ2 is not supported.
 */
static void prot_streams_direct_req(struct thread_smc_1_2_regs *args,
				    struct sp_session *caller_sp __unused)
{
	uint16_t src = FFA_SRC(args->a1);
	uint16_t dst = FFA_DST(args->a1);
	int32_t rc = FFA_INVALID_PARAMETERS;
	uint32_t out[4] = { };
	uint32_t w1 = 0;
	uint32_t w2 = 0;
	size_t i = 0;

	if (args->a0 != FFA_MSG_SEND_DIRECT_REQ_32 &&
	    args->a0 != FFA_MSG_SEND_DIRECT_REQ_64) {
		spmc_set_args(args, FFA_ERROR, FFA_PARAM_MBZ,
			      FFA_NOT_SUPPORTED, FFA_PARAM_MBZ,
			      FFA_PARAM_MBZ, FFA_PARAM_MBZ);
		return;
	}
	if (reg32(args, args->a1, &w1) && reg32(args, args->a2, &w2) && !w2)
		rc = prot_streams_msg(args, out);
	if (rc)
		memset(out, 0, sizeof(out));

	if (OPTEE_SMC_IS_64(args->a0))
		args->a0 = FFA_MSG_SEND_DIRECT_RESP_64;
	else
		args->a0 = FFA_MSG_SEND_DIRECT_RESP_32;
	args->a1 = SHIFT_U32(dst, 16) | src;
	args->a2 = FFA_PARAM_MBZ;
	args->a3 = (uint32_t)rc;
	args->a4 = out[0];
	args->a5 = out[1];
	args->a6 = out[2];
	args->a7 = out[3];
	for (i = 8; i < ARRAY_SIZE(args->a); i++)
		args->a[i] = 0;
}

static struct spmc_lsp_desc prot_streams_lsp __nex_data = {
	.name = "protected streams",
	.direct_req = prot_streams_direct_req,
	.properties = FFA_PART_PROP_DIRECT_REQ_RECV |
		      FFA_PART_PROP_AARCH64_STATE,
	.uuid_words = PROT_STREAMS_UUID,
};

static TEE_Result prot_streams_lsp_init(void)
{
	return spmc_register_lsp(&prot_streams_lsp);
}

nex_service_init_late(prot_streams_lsp_init);
