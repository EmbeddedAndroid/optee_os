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
#define COMPUTE		BIT(MOBJ_USE_CASE_SEC_COMPUTE)
#define AUDIO		BIT(MOBJ_USE_CASE_SEC_AUDIO)
#define ADSP_DAIS	"/soc@0/remoteproc@3000000/glink-edge/gpr/service@1/dais"
#define DPU		"/soc@0/display-subsystem@ae00000/display-controller@ae01000"
#define CDSP		"/soc@0/remoteproc@32300000/glink-edge/fastrpc"

#if defined(PLATFORM_FLAVOR_eliza)
/*
 * The codec decodes into protected frames and encodes from them; the
 * camera captures only into recording buffers. The display only reads:
 * decoded frames and the camera preview, which is a recording buffer.
 * A cDSP process in the content protection zone only reads decoded
 * frames and camera frames, and writes only its own memory, which no
 * other device reaches.
 * The ADSP only reads protected audio it plays, and nothing else.
 */
static const struct plat_devperm_policy policy[] = {
	{ ADSP_DAIS "/secure-stream", PTA_DEVPERM_READ, AUDIO },
#if defined(CFG_QCOM_GPU_SECURE_STREAM)
	/* The GPU renders into protected frames in secure mode */
	{ "/soc@0/gpu@3d00000/secure-stream", RW, PLAY | RECORD },
#endif
	{ "/soc@0/video-codec@aa00000/secure-bitstream", RW, PLAY | RECORD },
	{ "/soc@0/video-codec@aa00000/secure-non-pixel", RW, PLAY | RECORD },
	{ "/soc@0/video-codec@aa00000/secure-pixel", RW, PLAY | RECORD },
	{ "/soc@0/qcom,cam-smmu/msm-cam-smmu-secure", RW, RECORD },
#if defined(CFG_QCOM_DEVPERM_DISPLAY)
	{ DPU "/secure-fetch", PTA_DEVPERM_READ, PLAY | RECORD },
#endif
	{ CDSP "/compute-cb@9", RW, PLAY | RECORD | COMPUTE, PLAY | RECORD },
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
