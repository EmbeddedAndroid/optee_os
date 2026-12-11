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
 * On a platform that filters the sensors' CCI writes (see CCI_IO):
 * TEE_ERROR_ITEM_NOT_FOUND: no known sensor on that PHY;
 * TEE_ERROR_BAD_STATE: the sensor's CCI is not clocked;
 * TEE_ERROR_BUSY also: words wait in the sensor's CCI queues, or the
 * queues are out of step with the filter (reset the master first).
 * It may wait up to 100 us for a reset or halt of the master to be over.
 * The sensor's registers are not checked: a mode or test pattern set
 * before the call stays in force.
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
 * [out]    value[3].a (optional, may be TEE_PARAM_TYPE_NONE): 1 if the CSID
 *          is protected and its sensor's CCI writes are filtered (see
 *          CCI_IO), 0 if not; only writes made while protected are
 *          filtered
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
 * any access. On a platform with a sensor table, the commands loaded
 * into a queue are followed, and while a sensor's stream is protected
 * its master refuses (TEE_ERROR_ACCESS_DENIED): a write to the sensor
 * outside the registers its exposure control needs, or of a nonzero
 * value to one that may only be cleared; a command the filter does not
 * understand; a load into a full queue or after a reset or halt in the
 * same list; an execution count set inside a command. RESET_CMD and
 * HALT_REQ bits the driver never writes, a RESET_CMD without bit 0 and
 * a HALT_REQ naming no master are refused at any time. The first load
 * after a reset or halt may wait up to 100 us in the call for it to be
 * over. Only writes made while the sensor is protected are filtered. A
 * queue the filter lost track of (part of a refused command already
 * loaded, a halt or a partial reset inside a command) refuses every load
 * and start while the sensor is protected, until a full reset of its
 * master. The caller keeps its CCI clock vote across the call.
 * Checked in this order, before any access, after the parameter types
 * and size: the address (TEE_ERROR_ITEM_NOT_FOUND: no CCI there), the
 * list (TEE_ERROR_BAD_PARAMETERS), the CCI clock (TEE_ERROR_BAD_STATE),
 * the filter.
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
