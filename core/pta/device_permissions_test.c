// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * A backend for the device permissions PTA with made-up devices, and a
 * self-test of the PTA's rules against it at boot. For QEMU and tests:
 * it maps nothing.
 */

#include <initcall.h>
#include <kernel/device_permissions.h>
#include <mm/mobj.h>
#include <mm/protmem_lend.h>
#include <pta_device_permissions.h>
#include <string.h>
#include <trace.h>
#include <util.h>

#define RW		(PTA_DEVPERM_READ | PTA_DEVPERM_WRITE)
#define PLAY		BIT(MOBJ_USE_CASE_SEC_VIDEO_PLAY)
#define RECORD		BIT(MOBJ_USE_CASE_SEC_VIDEO_RECORD)

struct mock_dev {
	const char *path;
	uint32_t perm;
	uint32_t use_cases;
	uint32_t read_use_cases;
	uint64_t window;	/* device address of the first page */
	unsigned int pages;	/* window size */
	bool stuck;		/* unmap fails, as on a TLB sync timeout */
	unsigned int tries;	/* unmaps that failed */
	uint32_t mapped;	/* every permission the PTA mapped with */
	uint32_t last;		/* the permission of the last mapping */
	uint8_t used[DEVPERM_MAX_GRANTS + 1];
	uint32_t faults;
	uint32_t refuse;	/* use cases not allowed now */
	bool dead;		/* map fails and cannot be undone */
};

static struct mock_dev mock_devs[] = {
	{ .path = "/test/dev-rw", .perm = RW, .use_cases = PLAY | RECORD,
	  .window = 0x10000000, .pages = 64 },
	{ .path = "/test/dev-r", .perm = PTA_DEVPERM_READ,
	  .use_cases = RECORD, .window = 0x20000000, .pages = 64 },
	{ .path = "/test/dev-small", .perm = RW, .use_cases = PLAY,
	  .window = 0x30000000, .pages = 2 },
	{ .path = "/test/dev-stuck", .perm = RW, .use_cases = RECORD,
	  .window = 0x40000000, .pages = 8, .stuck = true },
	/* A display: reads both kinds of buffer, writes neither */
	{ .path = "/test/dev-display", .perm = PTA_DEVPERM_READ,
	  .use_cases = PLAY | RECORD, .window = 0x50000000, .pages = 8 },
	/* Room for more grants than the PTA keeps */
	{ .path = "/test/dev-many", .perm = PTA_DEVPERM_READ,
	  .use_cases = PLAY, .window = 0x60000000,
	  .pages = DEVPERM_MAX_GRANTS + 1 },
	/* Reads playback buffers, writes recording ones */
	{ .path = "/test/dev-reader", .perm = RW, .use_cases = PLAY | RECORD,
	  .read_use_cases = PLAY, .window = 0x70000000, .pages = 8 },
};

static struct mock_dev *const reader_mock = mock_devs + 6;

static uint32_t fill[DEVPERM_MAX_GRANTS];

static TEE_Result mock_get_device(const char *path, uint32_t *dev,
				  uint32_t *perm, uint32_t *use_cases,
				  uint32_t *read_use_cases)
{
	size_t i = 0;

	for (i = 0; i < ARRAY_SIZE(mock_devs); i++) {
		if (!strcmp(path, mock_devs[i].path)) {
			*dev = i;
			*perm = mock_devs[i].perm;
			*use_cases = mock_devs[i].use_cases;
			*read_use_cases = mock_devs[i].read_use_cases;
			return TEE_SUCCESS;
		}
	}
	return TEE_ERROR_ITEM_NOT_FOUND;
}

static TEE_Result mock_allow(uint32_t dev, enum mobj_use_case uc)
{
	return mock_devs[dev].refuse & BIT(uc) ? TEE_ERROR_ACCESS_DENIED :
						 TEE_SUCCESS;
}

/* First fit, page granular, contiguous */
static TEE_Result mock_map(uint32_t dev, paddr_t pa __unused, size_t size,
			   uint32_t perm, uint64_t *dev_addr)
{
	struct mock_dev *d = mock_devs + dev;
	unsigned int n = size / SMALL_PAGE_SIZE;
	unsigned int i = 0;
	unsigned int j = 0;

	if (d->dead)
		return TEE_ERROR_TARGET_DEAD;
	for (i = 0; i + n <= d->pages; i++) {
		for (j = 0; j < n && !d->used[i + j]; j++)
			;
		if (j == n)
			break;
	}
	if (i + n > d->pages)
		return TEE_ERROR_OUT_OF_MEMORY;
	memset(d->used + i, 1, n);
	d->mapped |= perm;
	d->last = perm;
	*dev_addr = d->window + i * SMALL_PAGE_SIZE;
	return TEE_SUCCESS;
}

static TEE_Result mock_unmap(uint32_t dev, uint64_t dev_addr, size_t size)
{
	struct mock_dev *d = mock_devs + dev;

	if (d->stuck) {
		d->tries++;
		return TEE_ERROR_BUSY;
	}
	memset(d->used + (dev_addr - d->window) / SMALL_PAGE_SIZE, 0,
	       size / SMALL_PAGE_SIZE);
	return TEE_SUCCESS;
}

static TEE_Result mock_info(uint32_t dev, uint32_t *faults, uint32_t *syndrome,
			    uint64_t *addr)
{
	*faults = mock_devs[dev].faults;
	*syndrome = 0;
	*addr = 0;
	mock_devs[dev].faults = 0;
	return TEE_SUCCESS;
}

static const struct devperm_backend mock_backend = {
	.get_device = mock_get_device,
	.allow = mock_allow,
	.map = mock_map,
	.unmap = mock_unmap,
	.info = mock_info,
};

#ifdef CFG_DEVICE_PERMISSIONS_SELFTEST
#define V_IN		TEE_PARAM_TYPE_VALUE_INPUT
#define V_OUT		TEE_PARAM_TYPE_VALUE_OUTPUT
#define NONE		TEE_PARAM_TYPE_NONE

/* Two lent ranges: 16 pages for playback, 4 for recording */
#define PLAY_PFN	0x80000
#define RECORD_PFN	0x90000

static unsigned int pass;
static unsigned int fail;

#define CHECK(cond) do { \
		if (cond) { \
			pass++; \
		} else { \
			fail++; \
			EMSG("devperm selftest: line %d: %s", \
			     __LINE__, #cond); \
		} \
	} while (0)

static TEE_Result get_dev(const char *path, size_t len, uint32_t *handle,
			  uint32_t *perm)
{
	TEE_Param p[TEE_NUM_PARAMS] = { };
	TEE_Result res = TEE_SUCCESS;

	p[0].memref.buffer = (void *)path;
	p[0].memref.size = len;
	res = devperm_invoke(PTA_DEVPERM_CMD_GET_DEVICE,
			     TEE_PARAM_TYPES(TEE_PARAM_TYPE_MEMREF_INPUT, V_OUT,
					     NONE, NONE), p);
	*handle = p[1].value.a;
	*perm = p[1].value.b;
	return res;
}

static TEE_Result get(const char *path, uint32_t *handle, uint32_t *perm)
{
	return get_dev(path, strlen(path) + 1, handle, perm);
}

static TEE_Result grant(uint32_t handle, uint32_t perm, uint64_t pfn,
			uint32_t npages, uint64_t *dev_addr, uint32_t *id)
{
	TEE_Param p[TEE_NUM_PARAMS] = { };
	TEE_Result res = TEE_SUCCESS;

	p[0].value.a = handle;
	p[0].value.b = perm;
	p[1].value.a = pfn;
	p[1].value.b = pfn >> 32;
	p[2].value.a = npages;
	res = devperm_invoke(PTA_DEVPERM_CMD_GRANT,
			     TEE_PARAM_TYPES(V_IN, V_IN, V_IN, V_OUT), p);
	*dev_addr = (uint64_t)p[3].value.a << SMALL_PAGE_SHIFT;
	*id = p[3].value.b;
	return res;
}

static TEE_Result revoke(uint32_t handle, uint32_t id)
{
	TEE_Param p[TEE_NUM_PARAMS] = { };

	p[0].value.a = handle;
	p[0].value.b = id;
	return devperm_invoke(PTA_DEVPERM_CMD_REVOKE,
			      TEE_PARAM_TYPES(V_IN, NONE, NONE, NONE), p);
}

static uint32_t live(uint32_t handle)
{
	TEE_Param p[TEE_NUM_PARAMS] = { };

	p[0].value.a = handle;
	if (devperm_invoke(PTA_DEVPERM_CMD_INFO,
			   TEE_PARAM_TYPES(V_IN, V_OUT, V_OUT, NONE), p))
		return UINT32_MAX;
	return p[1].value.a;
}

static void run(void)
{
	const paddr_t play = (paddr_t)PLAY_PFN << SMALL_PAGE_SHIFT;
	const paddr_t record = (paddr_t)RECORD_PFN << SMALL_PAGE_SHIFT;
	TEE_Param p[TEE_NUM_PARAMS] = { };
	uint32_t rw = 0, r = 0, small = 0, stuck = 0, disp = 0, perm = 0, h = 0;
	uint32_t many = 0, rd = 0, n = 0, t = 0;
	TEE_Result res = TEE_SUCCESS;
	uint32_t g1 = 0, g2 = 0, g3 = 0, g4 = 0, g = 0;
	uint64_t a1 = 0, a = 0;
	enum mobj_use_case uc = MOBJ_USE_CASE_NS_SHM;

	CHECK(!protmem_lend_add(MOBJ_USE_CASE_SEC_VIDEO_PLAY, play,
				16 * SMALL_PAGE_SIZE));
	/* Not protected yet: no pin */
	CHECK(protmem_lend_pin(play, SMALL_PAGE_SIZE, &uc) ==
	      TEE_ERROR_ITEM_NOT_FOUND);
	protmem_lend_commit(play, 16 * SMALL_PAGE_SIZE);
	CHECK(!protmem_lend_add(MOBJ_USE_CASE_SEC_VIDEO_RECORD, record,
				4 * SMALL_PAGE_SIZE));
	protmem_lend_commit(record, 4 * SMALL_PAGE_SIZE);

	/* Identity */
	CHECK(get("/nope", &h, &perm) == TEE_ERROR_ITEM_NOT_FOUND);
	CHECK(get_dev("/test/dev-rw", 12, &h, &perm) ==
	      TEE_ERROR_BAD_PARAMETERS);
	CHECK(devperm_invoke(PTA_DEVPERM_CMD_GET_DEVICE,
			     TEE_PARAM_TYPES(V_IN, V_OUT, NONE, NONE), p) ==
	      TEE_ERROR_BAD_PARAMETERS);
	CHECK(get("/test/dev-rw", &rw, &perm) == TEE_SUCCESS && perm == RW);
	CHECK(get("/test/dev-rw", &h, &perm) == TEE_SUCCESS && h == rw);
	CHECK(get("/test/dev-r", &r, &perm) == TEE_SUCCESS &&
	      perm == PTA_DEVPERM_READ && r != rw);
	CHECK(get("/test/dev-small", &small, &perm) == TEE_SUCCESS);
	CHECK(get("/test/dev-stuck", &stuck, &perm) == TEE_SUCCESS);
	CHECK(get("/test/dev-display", &disp, &perm) == TEE_SUCCESS &&
	      perm == PTA_DEVPERM_READ);
	CHECK(get("/test/dev-many", &many, &perm) == TEE_SUCCESS);
	CHECK(get("/test/dev-reader", &rd, &perm) == TEE_SUCCESS &&
	      perm == RW);

	/* Grants and their refusals */
	CHECK(grant(rw, RW, PLAY_PFN, 4, &a1, &g1) == TEE_SUCCESS &&
	      a1 == 0x10000000 && g1);
	CHECK(grant(rw, RW, 0xa0000, 1, &a, &g) == TEE_ERROR_ACCESS_DENIED);
	CHECK(grant(r, PTA_DEVPERM_READ, PLAY_PFN + 4, 1, &a, &g) ==
	      TEE_ERROR_ACCESS_DENIED);
	CHECK(grant(r, RW, RECORD_PFN, 1, &a, &g) == TEE_ERROR_ACCESS_DENIED);
	CHECK(grant(r, 0, RECORD_PFN, 1, &a, &g) == TEE_ERROR_ACCESS_DENIED);
	CHECK(grant(r, PTA_DEVPERM_READ, RECORD_PFN, 1, &a, &g2) ==
	      TEE_SUCCESS && a == 0x20000000);
	/* Past the end of the lent range */
	CHECK(grant(rw, RW, PLAY_PFN + 14, 4, &a, &g) ==
	      TEE_ERROR_ACCESS_DENIED);
	CHECK(grant(99, RW, PLAY_PFN, 1, &a, &g) == TEE_ERROR_ITEM_NOT_FOUND);
	CHECK(grant(rw, RW, PLAY_PFN, 0, &a, &g) == TEE_ERROR_BAD_PARAMETERS);
	CHECK(grant(rw, RW, UINT64_MAX >> 12, 2, &a, &g) ==
	      TEE_ERROR_BAD_PARAMETERS);
	/* One buffer, two grants at two device addresses */
	CHECK(grant(rw, PTA_DEVPERM_READ, PLAY_PFN, 4, &a, &g3) ==
	      TEE_SUCCESS && a == a1 + 4 * SMALL_PAGE_SIZE &&
	      mock_devs[0].last == PTA_DEVPERM_READ);
	CHECK(live(rw) == 2 && live(r) == 1);

	/* No reclaim while a device reaches the range */
	CHECK(protmem_lend_retire(play, 16 * SMALL_PAGE_SIZE) ==
	      TEE_ERROR_BUSY);

	/* Revoke */
	CHECK(revoke(rw, g1) == TEE_SUCCESS);
	CHECK(revoke(rw, g1) == TEE_ERROR_ITEM_NOT_FOUND);
	CHECK(revoke(rw, g2) == TEE_ERROR_ITEM_NOT_FOUND);
	CHECK(revoke(rw, g3) == TEE_SUCCESS);
	CHECK(live(rw) == 0);
	/* A read-only device takes either use case, never for writing */
	CHECK(grant(disp, RW, PLAY_PFN + 8, 1, &a, &g) ==
	      TEE_ERROR_ACCESS_DENIED);
	CHECK(grant(disp, PTA_DEVPERM_WRITE, RECORD_PFN + 2, 1, &a, &g) ==
	      TEE_ERROR_ACCESS_DENIED);
	CHECK(live(disp) == 0 && !mock_devs[4].mapped);
	CHECK(grant(disp, PTA_DEVPERM_READ, PLAY_PFN + 8, 2, &a, &g) ==
	      TEE_SUCCESS && a == 0x50000000);
	CHECK(grant(disp, PTA_DEVPERM_READ, RECORD_PFN + 2, 1, &a, &g4) ==
	      TEE_SUCCESS && a == 0x50002000);
	CHECK(revoke(disp, g) == TEE_SUCCESS);
	CHECK(revoke(disp, g4) == TEE_SUCCESS);
	CHECK(live(disp) == 0 && mock_devs[4].mapped == PTA_DEVPERM_READ);

	/* The backend refuses one use case for now; the other still works */
	mock_devs[4].refuse = PLAY;
	CHECK(grant(disp, PTA_DEVPERM_READ, PLAY_PFN + 8, 1, &a, &g) ==
	      TEE_ERROR_ACCESS_DENIED && live(disp) == 0);
	CHECK(grant(disp, PTA_DEVPERM_READ, RECORD_PFN + 2, 1, &a, &g) ==
	      TEE_SUCCESS);
	CHECK(revoke(disp, g) == TEE_SUCCESS);
	mock_devs[4].refuse = 0;

	/* The window space came back */
	CHECK(grant(rw, RW, PLAY_PFN, 1, &a, &g) == TEE_SUCCESS &&
	      a == 0x10000000);
	CHECK(revoke(rw, g) == TEE_SUCCESS);

	/*
	 * Read-only use case: whatever is asked and whoever else holds the
	 * buffer, before or after
	 */
	CHECK(grant(rd, RW, PLAY_PFN + 2, 1, &a, &g1) == TEE_SUCCESS &&
	      a == 0x70000000 && reader_mock->last == PTA_DEVPERM_READ);
	CHECK(grant(rd, PTA_DEVPERM_WRITE, PLAY_PFN + 3, 1, &a, &g) ==
	      TEE_ERROR_ACCESS_DENIED && live(rd) == 1);
	CHECK(grant(rw, RW, PLAY_PFN + 2, 1, &a, &g2) == TEE_SUCCESS &&
	      mock_devs[0].last == RW);
	CHECK(grant(disp, PTA_DEVPERM_READ, PLAY_PFN + 2, 1, &a, &g3) ==
	      TEE_SUCCESS);
	CHECK(grant(rd, RW, PLAY_PFN + 2, 1, &a, &g4) == TEE_SUCCESS &&
	      reader_mock->last == PTA_DEVPERM_READ);
	CHECK(revoke(rd, g4) == TEE_SUCCESS && revoke(disp, g3) == TEE_SUCCESS);
	CHECK(revoke(rw, g2) == TEE_SUCCESS);
	/* Its other use case as asked */
	CHECK(grant(rd, RW, RECORD_PFN, 1, &a, &g2) == TEE_SUCCESS &&
	      reader_mock->last == RW);
	CHECK(grant(rd, PTA_DEVPERM_READ, RECORD_PFN + 1, 1, &a, &g3) ==
	      TEE_SUCCESS && reader_mock->last == PTA_DEVPERM_READ);
	CHECK(grant(rd, PTA_DEVPERM_WRITE, RECORD_PFN + 1, 1, &a, &g4) ==
	      TEE_SUCCESS && reader_mock->last == PTA_DEVPERM_WRITE);
	CHECK(revoke(rd, g1) == TEE_SUCCESS && revoke(rd, g2) == TEE_SUCCESS);
	CHECK(revoke(rd, g3) == TEE_SUCCESS && revoke(rd, g4) == TEE_SUCCESS);
	CHECK(live(rd) == 0 && reader_mock->mapped == RW);
	/* A refused grant left no pin */
	CHECK(protmem_lend_retire(play, 16 * SMALL_PAGE_SIZE) == TEE_SUCCESS);
	protmem_lend_remove(play, 16 * SMALL_PAGE_SIZE);
	CHECK(!protmem_lend_add(MOBJ_USE_CASE_SEC_VIDEO_PLAY, play,
				16 * SMALL_PAGE_SIZE));
	protmem_lend_commit(play, 16 * SMALL_PAGE_SIZE);

	/* The table fills: r holds one grant, the rest go to dev-many */
	for (n = 0; n < DEVPERM_MAX_GRANTS; n++) {
		res = grant(many, PTA_DEVPERM_READ, PLAY_PFN, 1, &a, fill + n);
		if (res)
			break;
	}
	CHECK(n == DEVPERM_MAX_GRANTS - 1 && res == TEE_ERROR_OUT_OF_MEMORY);
	CHECK(live(many) == n && live(r) == 1);
	CHECK(revoke(many, fill[0]) == TEE_SUCCESS);
	CHECK(grant(many, PTA_DEVPERM_READ, PLAY_PFN, 1, &a, fill) ==
	      TEE_SUCCESS);
	while (n && revoke(many, fill[n - 1]) == TEE_SUCCESS)
		n--;
	CHECK(!n && live(many) == 0);

	/* A map that cannot be undone keeps the buffer pinned */
	mock_devs[4].dead = true;
	CHECK(grant(disp, PTA_DEVPERM_READ, PLAY_PFN, 1, &a, &g) ==
	      TEE_ERROR_TARGET_DEAD && live(disp) == 0);
	mock_devs[4].dead = false;
	CHECK(protmem_lend_retire(play, 16 * SMALL_PAGE_SIZE) ==
	      TEE_ERROR_BUSY);
	protmem_lend_unpin(play, SMALL_PAGE_SIZE);

	/* Reclaim once free; a range being reclaimed takes no grant */
	CHECK(protmem_lend_retire(play, 16 * SMALL_PAGE_SIZE) == TEE_SUCCESS);
	CHECK(grant(rw, RW, PLAY_PFN, 1, &a, &g) == TEE_ERROR_ACCESS_DENIED);
	protmem_lend_remove(play, 16 * SMALL_PAGE_SIZE);
	CHECK(!protmem_lend_add(MOBJ_USE_CASE_SEC_VIDEO_PLAY, play,
				16 * SMALL_PAGE_SIZE));
	protmem_lend_commit(play, 16 * SMALL_PAGE_SIZE);

	/* Window exhaustion: refused, earlier grants intact */
	CHECK(grant(small, RW, PLAY_PFN, 2, &a, &g4) == TEE_SUCCESS);
	CHECK(grant(small, RW, PLAY_PFN + 2, 1, &a, &g) ==
	      TEE_ERROR_OUT_OF_MEMORY);
	CHECK(live(small) == 1);

	/* A revoke that fails keeps the grant and the pin */
	CHECK(grant(stuck, RW, RECORD_PFN + 1, 1, &a, &g) == TEE_SUCCESS);
	CHECK(revoke(stuck, g) == TEE_ERROR_BUSY);
	CHECK(live(stuck) == 1);
	CHECK(grant(stuck, RW, RECORD_PFN + 2, 1, &a, &g) == TEE_SUCCESS);

	/* RESET revokes what it can, trying a stuck device once */
	t = mock_devs[3].tries;
	CHECK(devperm_invoke(PTA_DEVPERM_CMD_RESET,
			     TEE_PARAM_TYPES(NONE, NONE, NONE, NONE), p) ==
	      TEE_ERROR_BUSY);
	CHECK(live(small) == 0 && live(r) == 0 && live(stuck) == 2);
	CHECK(mock_devs[3].tries == t + 1);
	CHECK(protmem_lend_retire(play, 16 * SMALL_PAGE_SIZE) == TEE_SUCCESS);
	CHECK(protmem_lend_retire(record, 4 * SMALL_PAGE_SIZE) ==
	      TEE_ERROR_BUSY);

	/* Leave nothing behind: the stuck device recovers, RESET clears it */
	mock_devs[3].stuck = false;
	CHECK(devperm_invoke(PTA_DEVPERM_CMD_RESET,
			     TEE_PARAM_TYPES(NONE, NONE, NONE, NONE), p) ==
	      TEE_SUCCESS);
	CHECK(live(stuck) == 0);
	CHECK(protmem_lend_retire(record, 4 * SMALL_PAGE_SIZE) == TEE_SUCCESS);
	protmem_lend_remove(play, 16 * SMALL_PAGE_SIZE);
	protmem_lend_remove(record, 4 * SMALL_PAGE_SIZE);
}
#endif

static TEE_Result devperm_mock_init(void)
{
	TEE_Result res = devperm_register_backend(&mock_backend);

	if (res)
		return res;
#ifdef CFG_DEVICE_PERMISSIONS_SELFTEST
	run();
	IMSG("devperm selftest: pass %u fail %u", pass, fail);
#endif
	return TEE_SUCCESS;
}
driver_init_late(devperm_mock_init);
