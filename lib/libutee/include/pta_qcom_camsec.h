/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */
#ifndef __PTA_QCOM_CAMSEC_H
#define __PTA_QCOM_CAMSEC_H

#include <stdint.h>

/*
 * Camera content protection: the secure world's side of a secure camera
 * session. The camera driver (TEE_LOGIN_REE_KERNEL) protects the path from
 * a CSID through its TFE to protected memory, and configures the
 * protected outputs of the offline blocks. A TA that consumes protected
 * frames (TEE_LOGIN_TRUSTED_APP) reads the protection state of the CSID
 * its frames come from. No other caller is accepted.
 *
 * What a session protects stays owned by that session: closing it (or
 * the camera driver's TEE context going away) unprotects it. While a
 * CSID is protected it takes data only from the PHY the driver names; the
 * lanes are recorded and reported, not bound in hardware.
 */
#define PTA_QCOM_CAMSEC_UUID { 0x2a7c3b61, 0x8d4e, 0x4f0a, \
		{ 0xb5, 0x19, 0x6e, 0x30, 0xc2, 0x8f, 0x47, 0xd1 } }

/*
 * Protect or unprotect the path of one sensor (ITrustedCameraDriver
 * dynamicProtectSensor). Camera driver only.
 *
 * [in]     value[0].a: CSID mask (exactly one CSID), value[0].b: CDM mask
 * [in]     value[1].a: VC mask
 * [in]     value[2].a: PHY lane selection mask: BIT(PHY) in bits 7:0,
 *          C-PHY lanes in bits 18:16, D-PHY lanes in bits 27:24, no other
 *          bit; while protected the CSID takes data from that PHY only
 * [inout]  value[3].a: 1 protect, 0 unprotect; out: the session token
 *          (protect), to be given back in value[3].b on unprotect
 *
 * TEE_ERROR_BUSY: the CSID is protected by another protect call; the same
 * session unprotects it first with its token.
 * TEE_ERROR_ACCESS_DENIED: unprotect with a token that does not own it.
 * TEE_ERROR_BAD_STATE: the camera blocks are not clocked.
 */
#define PTA_QCOM_CAMSEC_PROTECT_SENSOR	0

/*
 * Make output ports of an offline block (IPE or OFE) protected or not for
 * the session that owns the block (dynamicConfigurePortsV2). Camera
 * driver only.
 *
 * [in]     value[0].a: PTA_QCOM_CAMSEC_HW_*, value[0].b: block instance mask
 * [in]     value[1].a: 1 protected, 0 not; value[1].b: session token
 * [in]     memref[2]: uint32_t port ids
 *
 * Only the display ports of the IPE may be made non-protected.
 */
#define PTA_QCOM_CAMSEC_CONFIG_PORTS	1

#define PTA_QCOM_CAMSEC_HW_IPE		1
#define PTA_QCOM_CAMSEC_HW_OFE		2

/*
 * Protection state of one CSID. Camera driver and TAs.
 *
 * [in]     value[0].a: CSID index
 * [out]    value[1].a: 1 protected, 0 not; value[1].b: epoch (incremented
 *          on every protect and unprotect of this CSID)
 * [out]    value[2].a: PHY lane selection mask as the driver gave it (the
 *          PHY is enforced, the lanes are not), value[2].b: VC mask
 *
 * A consumer reads it before and after it uses a frame and drops the
 * frame if the epoch moved or the CSID is not protected.
 */
#define PTA_QCOM_CAMSEC_STATE		2

/*
 * Register accesses to a CCI (the sensors' I2C masters), for platforms
 * that keep the CCI from the normal world. Camera driver only.
 *
 * [in]     value[0].a: low 32 bits of the CCI's physical base address,
 *          value[0].b: high 32 bits
 * [inout]  memref[1]: struct pta_qcom_camsec_cci_op[], at most
 *          PTA_QCOM_CAMSEC_CCI_MAX_OPS; a read fills in val
 *
 * Reads are accepted on the CCI registers the camera driver uses, writes
 * on the ones it writes; one refused entry refuses the whole list before
 * any access. The I2C transactions written to the queues are not
 * inspected. The caller keeps its CCI clock vote across the call.
 * Checked in this order, before any access: the address
 * (TEE_ERROR_ITEM_NOT_FOUND: no CCI there), the list
 * (TEE_ERROR_BAD_PARAMETERS), the CCI clock (TEE_ERROR_BAD_STATE).
 */
#define PTA_QCOM_CAMSEC_CCI_IO		3

#define PTA_QCOM_CAMSEC_CCI_READ	0
#define PTA_QCOM_CAMSEC_CCI_WRITE	1
#define PTA_QCOM_CAMSEC_CCI_MAX_OPS	16

struct pta_qcom_camsec_cci_op {
	uint32_t off;
	uint32_t val;
	uint32_t op;	/* PTA_QCOM_CAMSEC_CCI_READ or _WRITE */
	uint32_t pad;	/* 0 */
};

#endif /* __PTA_QCOM_CAMSEC_H */
