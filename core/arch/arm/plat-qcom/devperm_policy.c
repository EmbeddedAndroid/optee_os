// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <kernel/device_permissions.h>
#include <mm/mobj.h>
#include <pta_device_permissions.h>
#include <util.h>

#define RW		(PTA_DEVPERM_READ | PTA_DEVPERM_WRITE)
#define PLAY		BIT(MOBJ_USE_CASE_SEC_VIDEO_PLAY)
#define RECORD		BIT(MOBJ_USE_CASE_SEC_VIDEO_RECORD)

#if defined(PLATFORM_FLAVOR_eliza)
/*
 * The codec decodes into protected frames and encodes from them; the
 * camera captures only into recording buffers.
 */
static const struct plat_devperm_policy policy[] = {
	{ "/soc@0/video-codec@aa00000/secure-bitstream", RW, PLAY | RECORD },
	{ "/soc@0/video-codec@aa00000/secure-non-pixel", RW, PLAY | RECORD },
	{ "/soc@0/video-codec@aa00000/secure-pixel", RW, PLAY | RECORD },
	{ "/soc@0/qcom,cam-smmu/msm-cam-smmu-secure", RW, RECORD },
};

const struct plat_devperm_policy *plat_devperm_policy(size_t *count)
{
	*count = ARRAY_SIZE(policy);
	return policy;
}
#elif defined(PLATFORM_FLAVOR_lemans) || defined(PLATFORM_FLAVOR_monaco)
/*
 * The codec decodes into protected frames and encodes from them; Monaco has
 * the same codec and streams.
 */
static const struct plat_devperm_policy policy[] = {
	{ "/soc@0/video-codec@aa00000/secure-bitstream", RW, PLAY | RECORD },
	{ "/soc@0/video-codec@aa00000/secure-non-pixel", RW, PLAY | RECORD },
	{ "/soc@0/video-codec@aa00000/secure-pixel", RW, PLAY | RECORD },
};

const struct plat_devperm_policy *plat_devperm_policy(size_t *count)
{
	*count = ARRAY_SIZE(policy);
	return policy;
}
#else
const struct plat_devperm_policy *plat_devperm_policy(size_t *count)
{
	*count = 0;
	return NULL;
}
#endif
