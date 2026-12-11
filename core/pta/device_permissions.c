// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <kernel/device_permissions.h>
#include <kernel/pseudo_ta.h>
#include <kernel/spinlock.h>
#include <kernel/tee_ta_manager.h>
#include <mm/mobj.h>
#include <mm/protmem_lend.h>
#include <pta_device_permissions.h>
#include <string.h>
#include <trace.h>
#include <util.h>

#define PTA_NAME		"device_permissions.pta"
#define MAX_PATH		256
#define MAX_DEVICES		16
#define MAX_GRANTS		DEVPERM_MAX_GRANTS
/* 4 GiB per grant at most */
#define MAX_GRANT_PAGES		BIT(20)
#define PERM_MASK		(PTA_DEVPERM_READ | PTA_DEVPERM_WRITE)

struct device {
	bool used;
	uint32_t dev;
	uint32_t perm;
	uint32_t use_cases;
	uint32_t read_use_cases;
};

struct grant {
	uint32_t id;	/* 0: free */
	uint32_t handle;
	paddr_t pa;
	size_t size;
	uint64_t dev_addr;
};

static const struct devperm_backend *backend;
/* Handle h is devices[h - 1] */
static struct device devices[MAX_DEVICES];
static struct grant grants[MAX_GRANTS];
static uint32_t next_id = 1;
static unsigned int lock = SPINLOCK_UNLOCK;

TEE_Result devperm_register_backend(const struct devperm_backend *be)
{
	if (backend)
		return TEE_ERROR_BAD_STATE;
	backend = be;
	return TEE_SUCCESS;
}

static struct device *get_handle(uint32_t handle)
{
	if (!handle || handle > MAX_DEVICES || !devices[handle - 1].used)
		return NULL;
	return devices + handle - 1;
}

static struct grant *find_grant(uint32_t handle, uint32_t id)
{
	size_t i = 0;

	for (i = 0; id && i < MAX_GRANTS; i++)
		if (grants[i].id == id && grants[i].handle == handle)
			return grants + i;
	return NULL;
}

static TEE_Result get_device(uint32_t ptypes, TEE_Param p[TEE_NUM_PARAMS])
{
	const uint32_t exp = TEE_PARAM_TYPES(TEE_PARAM_TYPE_MEMREF_INPUT,
					     TEE_PARAM_TYPE_VALUE_OUTPUT,
					     TEE_PARAM_TYPE_NONE,
					     TEE_PARAM_TYPE_NONE);
	char path[MAX_PATH] = { };
	struct device d = { .used = true };
	TEE_Result res = TEE_SUCCESS;
	size_t i = 0;

	if (ptypes != exp || !p[0].memref.buffer || !p[0].memref.size ||
	    p[0].memref.size > MAX_PATH)
		return TEE_ERROR_BAD_PARAMETERS;
	memcpy(path, p[0].memref.buffer, p[0].memref.size);
	if (strnlen(path, p[0].memref.size) == p[0].memref.size)
		return TEE_ERROR_BAD_PARAMETERS;

	res = backend->get_device(path, &d.dev, &d.perm, &d.use_cases,
				  &d.read_use_cases);
	if (res)
		return res;
	d.perm &= PERM_MASK;

	for (i = 0; i < MAX_DEVICES; i++)
		if (devices[i].used && devices[i].dev == d.dev)
			break;
	if (i == MAX_DEVICES)
		for (i = 0; i < MAX_DEVICES; i++)
			if (!devices[i].used)
				break;
	if (i == MAX_DEVICES)
		return TEE_ERROR_OUT_OF_MEMORY;
	devices[i] = d;

	p[1].value.a = i + 1;
	p[1].value.b = d.perm;
	return TEE_SUCCESS;
}

static TEE_Result grant(uint32_t ptypes, TEE_Param p[TEE_NUM_PARAMS])
{
	const uint32_t exp = TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_VALUE_OUTPUT);
	uint64_t pfn = reg_pair_to_64(p[1].value.b, p[1].value.a);
	uint32_t perm = p[0].value.b;
	size_t npages = p[2].value.a;
	enum mobj_use_case uc = MOBJ_USE_CASE_NS_SHM;
	struct grant *g = NULL;
	struct device *d = NULL;
	TEE_Result res = TEE_SUCCESS;
	uint64_t dev_addr = 0;
	paddr_t pa = 0;
	size_t size = 0;
	size_t i = 0;

	if (ptypes != exp || !npages || npages > MAX_GRANT_PAGES ||
	    pfn > (UINT64_MAX >> SMALL_PAGE_SHIFT) - npages)
		return TEE_ERROR_BAD_PARAMETERS;
	pa = pfn << SMALL_PAGE_SHIFT;
	size = npages << SMALL_PAGE_SHIFT;
	if ((uint64_t)pa != pfn << SMALL_PAGE_SHIFT)
		return TEE_ERROR_BAD_PARAMETERS;

	d = get_handle(p[0].value.a);
	if (!d)
		return TEE_ERROR_ITEM_NOT_FOUND;
	if (!perm || (perm & ~d->perm))
		return TEE_ERROR_ACCESS_DENIED;

	for (i = 0; i < MAX_GRANTS; i++)
		if (!grants[i].id)
			break;
	if (i == MAX_GRANTS)
		return TEE_ERROR_OUT_OF_MEMORY;
	g = grants + i;

	if (protmem_lend_pin(pa, size, &uc))
		return TEE_ERROR_ACCESS_DENIED;
	if (!(d->use_cases & BIT(uc))) {
		res = TEE_ERROR_ACCESS_DENIED;
		goto err;
	}
	if (d->read_use_cases & BIT(uc))
		perm &= ~PTA_DEVPERM_WRITE;
	if (!perm) {
		res = TEE_ERROR_ACCESS_DENIED;
		goto err;
	}
	if (backend->allow) {
		res = backend->allow(d->dev, uc);
		if (res)
			goto err;
	}
	res = backend->map(d->dev, pa, size, perm, &dev_addr);
	/* Undoing it failed: the device may still reach it, the pin stays */
	if (res == TEE_ERROR_TARGET_DEAD)
		return res;
	if (res)
		goto err;

	*g = (struct grant){
		.id = next_id, .handle = p[0].value.a, .pa = pa, .size = size,
		.dev_addr = dev_addr,
	};
	next_id = next_id == UINT32_MAX ? 1 : next_id + 1;
	p[3].value.a = dev_addr >> SMALL_PAGE_SHIFT;
	p[3].value.b = g->id;
	return TEE_SUCCESS;
err:
	protmem_lend_unpin(pa, size);
	return res;
}

static TEE_Result revoke_one(struct grant *g)
{
	struct device *d = get_handle(g->handle);
	TEE_Result res = backend->unmap(d->dev, g->dev_addr, g->size);

	/* The device may still reach it: the grant and the pin stay */
	if (res) {
		EMSG("devperm: grant %"PRIu32" not revoked: %#"PRIx32,
		     g->id, res);
		return res;
	}
	protmem_lend_unpin(g->pa, g->size);
	*g = (struct grant){ };
	return TEE_SUCCESS;
}

static TEE_Result revoke(uint32_t ptypes, TEE_Param p[TEE_NUM_PARAMS])
{
	const uint32_t exp = TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_NONE,
					     TEE_PARAM_TYPE_NONE,
					     TEE_PARAM_TYPE_NONE);
	struct grant *g = NULL;

	if (ptypes != exp)
		return TEE_ERROR_BAD_PARAMETERS;
	g = find_grant(p[0].value.a, p[0].value.b);
	if (!g)
		return TEE_ERROR_ITEM_NOT_FOUND;
	return revoke_one(g);
}

static TEE_Result info(uint32_t ptypes, TEE_Param p[TEE_NUM_PARAMS])
{
	const uint32_t exp = TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_VALUE_OUTPUT,
					     TEE_PARAM_TYPE_VALUE_OUTPUT,
					     TEE_PARAM_TYPE_NONE);
	struct device *d = NULL;
	TEE_Result res = TEE_SUCCESS;
	uint32_t live = 0;
	uint64_t addr = 0;
	size_t i = 0;

	if (ptypes != exp)
		return TEE_ERROR_BAD_PARAMETERS;
	d = get_handle(p[0].value.a);
	if (!d)
		return TEE_ERROR_ITEM_NOT_FOUND;
	for (i = 0; i < MAX_GRANTS; i++)
		if (grants[i].id && grants[i].handle == p[0].value.a)
			live++;
	res = backend->info(d->dev, &p[1].value.b, &p[2].value.a, &addr);
	if (res)
		return res;
	p[1].value.a = live;
	p[2].value.b = addr;
	return TEE_SUCCESS;
}

static TEE_Result reset(uint32_t ptypes)
{
	TEE_Result res = TEE_SUCCESS;
	uint32_t stuck = 0;
	size_t i = 0;

	if (ptypes != TEE_PARAM_TYPES(TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE,
				      TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE))
		return TEE_ERROR_BAD_PARAMETERS;
	/*
	 * Interrupts are masked and a stuck SMMU fails an unmap only after
	 * its TLB sync timeout: one try per device, not per grant.
	 */
	for (i = 0; i < MAX_GRANTS; i++) {
		if (!grants[i].id || stuck & BIT(grants[i].handle - 1))
			continue;
		if (revoke_one(grants + i)) {
			stuck |= BIT(grants[i].handle - 1);
			res = TEE_ERROR_BUSY;
		}
	}
	return res;
}

TEE_Result devperm_invoke(uint32_t cmd, uint32_t ptypes,
			  TEE_Param params[TEE_NUM_PARAMS])
{
	TEE_Result res = TEE_ERROR_NOT_IMPLEMENTED;
	uint32_t exc = 0;

	if (!backend)
		return TEE_ERROR_NOT_SUPPORTED;

	exc = cpu_spin_lock_xsave(&lock);
	switch (cmd) {
	case PTA_DEVPERM_CMD_GET_DEVICE:
		res = get_device(ptypes, params);
		break;
	case PTA_DEVPERM_CMD_GRANT:
		res = grant(ptypes, params);
		break;
	case PTA_DEVPERM_CMD_REVOKE:
		res = revoke(ptypes, params);
		break;
	case PTA_DEVPERM_CMD_INFO:
		res = info(ptypes, params);
		break;
	case PTA_DEVPERM_CMD_RESET:
		res = reset(ptypes);
		break;
	default:
		break;
	}
	cpu_spin_unlock_xrestore(&lock, exc);

	return res;
}

static TEE_Result open_session(uint32_t ptypes __unused,
			       TEE_Param par[TEE_NUM_PARAMS] __unused,
			       void **session __unused)
{
	struct ts_session *ts = ts_get_current_session();
	struct tee_ta_session *s = to_ta_session(ts);

	if (s->clnt_id.login != TEE_LOGIN_REE_KERNEL)
		return TEE_ERROR_ACCESS_DENIED;
	if (!backend)
		return TEE_ERROR_NOT_SUPPORTED;
	return TEE_SUCCESS;
}

static TEE_Result invoke_command(void *session __unused, uint32_t cmd,
				 uint32_t ptypes,
				 TEE_Param params[TEE_NUM_PARAMS])
{
	return devperm_invoke(cmd, ptypes, params);
}

pseudo_ta_register(.uuid = PTA_DEVICE_PERMISSIONS_UUID, .name = PTA_NAME,
		   .flags = PTA_DEFAULT_FLAGS | TA_FLAG_CONCURRENT,
		   .open_session_entry_point = open_session,
		   .invoke_command_entry_point = invoke_command);
