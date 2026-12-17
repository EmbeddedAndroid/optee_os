// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * The device services (peripheral authentication, camera security,
 * device permissions) act for whoever owns the devices. Under a
 * hypervisor that runs several normal world endpoints, only that owner's
 * FF-A endpoint may open or use a session of them: another guest could
 * otherwise take or drive the single PAS session or grant protected
 * buffers to devices it does not own.
 *
 * The owner is CFG_QCOM_DEVICE_OWNER_ENDPOINT (0: the pKVM host, or the
 * OS when there is no hypervisor) until endpoint 0 names another one with
 * OPTEE_FFA_SET_DEVICE_OWNER, once. Xen checks the source of every
 * guest message, so there only Xen sends as endpoint 0 and it names its
 * hardware domain before that domain runs; under pKVM endpoint 0 is the
 * host, the default owner.
 */

#include <kernel/spinlock.h>
#include <kernel/thread_spmc.h>
#include <pta_device_permissions.h>
#include <pta_qcom_camsec.h>
#include <string.h>
#include <tee/entry_std.h>
#include <trace.h>

#ifndef CFG_CORE_FFA
#error CFG_QCOM_DEVICE_OWNER needs the FF-A ABI (CFG_CORE_FFA)
#endif

#define TA_PAS_UUID { 0xcff7d191, 0x7ca0, 0x4784, \
		{ 0xaf, 0x13, 0x48, 0x22, 0x3b, 0x9a, 0x4f, 0xbe } }

static const TEE_UUID owner_only[] = {
	TA_PAS_UUID,
	PTA_QCOM_CAMSEC_UUID,
	PTA_DEVICE_PERMISSIONS_UUID,
};

static unsigned int owner_lock = SPINLOCK_UNLOCK;
static uint16_t owner = CFG_QCOM_DEVICE_OWNER_ENDPOINT;
static bool owner_named;

TEE_Result optee_ffa_set_device_owner(uint16_t caller, uint32_t endpoint)
{
	TEE_Result res = TEE_SUCCESS;
	uint32_t exceptions = 0;

	if (caller)
		return TEE_ERROR_ACCESS_DENIED;
	/* A normal world endpoint: bit 15 clear */
	if (endpoint & ~(uint32_t)(UINT16_MAX >> 1))
		return TEE_ERROR_BAD_PARAMETERS;

	exceptions = cpu_spin_lock_xsave(&owner_lock);
	if (!owner_named) {
		owner = endpoint;
		owner_named = true;
	} else if (owner != endpoint) {
		res = TEE_ERROR_ACCESS_DENIED;
	}
	cpu_spin_unlock_xrestore(&owner_lock, exceptions);

	if (res)
		EMSG("device owner is %#x, not changed to %#"PRIx32,
		     owner, endpoint);
	else
		IMSG("device owner: endpoint %#"PRIx32, endpoint);

	return res;
}

bool plat_ns_may_use_ta(const TEE_UUID *uuid)
{
	uint16_t caller = thread_spmc_get_ns_caller();
	uint32_t exceptions = 0;
	uint16_t o = 0;
	size_t n = 0;

	for (n = 0; n < ARRAY_SIZE(owner_only); n++) {
		if (memcmp(uuid, &owner_only[n], sizeof(*uuid)))
			continue;
		exceptions = cpu_spin_lock_xsave(&owner_lock);
		o = owner;
		cpu_spin_unlock_xrestore(&owner_lock, exceptions);
		if (caller == o)
			return true;
		IMSG("endpoint %#x may not use %pUl", caller, (void *)uuid);
		return false;
	}

	return true;
}
