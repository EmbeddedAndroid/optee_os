// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * The secure streams of devices, from the embedded DT: every node marked
 * "iommu-protected" names its stream with "iommus", at the same path as
 * in the kernel's DT. They are claimed and parked at boot, and the device
 * permissions PTA maps buffers into them.
 */

#include <drivers/qcom/smmu.h>
#include <initcall.h>
#include <kernel/device_permissions.h>
#include <kernel/dt.h>
#include <kernel/mutex.h>
#include <kernel/prot_streams.h>
#include <libfdt.h>
#include <mm/core_memprot.h>
#include <mm/core_mmu.h>
#include <mm/mobj.h>
#include <pta_device_permissions.h>
#include <string.h>
#include <trace.h>
#include <util.h>

#define MAX_DEVS		16
#define MAX_EXTENTS		256
#define MAX_HOLES		4
#define POOL_PAGES		CFG_QCOM_SMMU_POOL_PAGES
/* Device addresses of a device without a reservation: 32-bit, not page 0 */
#define DEFAULT_START		SMALL_PAGE_SIZE
#define DEFAULT_END		BIT64(32)

struct extent {
	uint64_t start;
	uint64_t end;	/* 0: free slot */
};

struct dev {
	int node;
	int smmu_node;
	const struct plat_devperm_policy *policy;
	struct qcom_smmu_stream *stream;
	uint32_t smr;
	uint64_t win_start;
	uint64_t win_end;
	/* Ranges of the window the device must not use */
	struct extent holes[MAX_HOLES];
	struct extent used[MAX_EXTENTS];
	uint32_t faults;	/* since the last INFO */
	uint32_t seen;		/* since boot, for the log */
	uint32_t last_fsr;
	uint64_t last_far;
};

static struct dev devs[MAX_DEVS];
static size_t nr_devs;
/* The late claim runs from the PAS PTA, beside device permissions calls */
static struct mutex devs_lock = MUTEX_INITIALIZER;

#ifdef CFG_QCOM_GPU_SECURE_STREAM
#define LATE_POOL_PAGES		CFG_QCOM_GPU_STREAM_POOL_PAGES
/* The SMMU marked qcom,late-claim, claimed from its device's start */
static int late_node = -1;
static bool late_claimed;
#endif

static const struct plat_devperm_policy *find_policy(const char *path)
{
	const struct plat_devperm_policy *p = NULL;
	size_t n = 0;
	size_t i = 0;

	p = plat_devperm_policy(&n);
	for (i = 0; i < n; i++)
		if (!strcmp(p[i].path, path))
			return p + i;
	return NULL;
}

static bool overlaps(const struct extent *e, uint64_t s, uint64_t end)
{
	return e->end && s < e->end && end > e->start;
}

/* First fit in the window, avoiding the holes and what is in use */
static TEE_Result window_alloc(struct dev *d, size_t size, uint64_t *addr)
{
	struct extent *slot = NULL;
	uint64_t s = d->win_start;
	bool moved = true;
	size_t i = 0;

	for (i = 0; i < MAX_EXTENTS && !slot; i++)
		if (!d->used[i].end)
			slot = d->used + i;
	if (!slot)
		return TEE_ERROR_OUT_OF_MEMORY;

	/* Bounds are checked again after every move */
	while (moved) {
		moved = false;
		if (s + size < s || s + size > d->win_end)
			return TEE_ERROR_OUT_OF_MEMORY;
		for (i = 0; i < MAX_HOLES && !moved; i++)
			if (overlaps(d->holes + i, s, s + size)) {
				s = d->holes[i].end;
				moved = true;
			}
		for (i = 0; i < MAX_EXTENTS && !moved; i++)
			if (overlaps(d->used + i, s, s + size)) {
				s = d->used[i].end;
				moved = true;
			}
	}
	*slot = (struct extent){ .start = s, .end = s + size };
	*addr = s;
	return TEE_SUCCESS;
}

static void window_free(struct dev *d, uint64_t addr)
{
	size_t i = 0;

	for (i = 0; i < MAX_EXTENTS; i++)
		if (d->used[i].end && d->used[i].start == addr)
			d->used[i] = (struct extent){ };
}

static TEE_Result get_device(const char *path, uint32_t *id, uint32_t *perm,
			     uint32_t *use_cases, uint32_t *read_use_cases)
{
	void *fdt = get_embedded_dt();
	int node = 0;
	size_t i = 0;

	if (!fdt)
		return TEE_ERROR_ITEM_NOT_FOUND;
	node = fdt_path_offset(fdt, path);
	if (node < 0)
		return TEE_ERROR_ITEM_NOT_FOUND;
	for (i = 0; i < nr_devs; i++) {
		if (devs[i].node != node)
			continue;
		if (!devs[i].stream || !devs[i].policy)
			return TEE_ERROR_ITEM_NOT_FOUND;
		*id = i;
		*perm = devs[i].policy->perm;
		*use_cases = devs[i].policy->use_cases;
		*read_use_cases = devs[i].policy->read_use_cases;
		return TEE_SUCCESS;
	}
	return TEE_ERROR_ITEM_NOT_FOUND;
}

/*
 * The bank keeps the first fault until it is cleared, so this counts the
 * polls that found one and logs at most one line per map, unmap or INFO
 * however often the device faulted in between.
 */
static void poll_fault(struct dev *d)
{
	uint32_t fsr = 0;
	uint64_t far = 0;

	qcom_smmu_read_fault(d->stream, &fsr, &far);
	if (!fsr)
		return;
	d->faults++;
	d->seen++;
	d->last_fsr = fsr;
	d->last_far = far;
	EMSG("qcom-smmu: sid %#"PRIx32" fault %"PRIu32": fsr %#"PRIx32
	     " far %#"PRIx64, d->smr & 0xffff, d->seen, fsr, far);
}

static TEE_Result smmu_allow(uint32_t id, enum mobj_use_case uc)
{
	const struct plat_devperm_policy *p = devs[id].policy;

	return p->allow ? p->allow(uc) : TEE_SUCCESS;
}

static TEE_Result map(uint32_t id, paddr_t pa, size_t size, uint32_t perm,
		      uint64_t *dev_addr)
{
	struct dev *d = devs + id;
	TEE_Result res = TEE_SUCCESS;
	uint32_t prot = 0;

	if (id >= nr_devs || !d->stream)
		return TEE_ERROR_BAD_PARAMETERS;
	if (perm & PTA_DEVPERM_READ)
		prot |= QCOM_SMMU_READ;
	if (perm & PTA_DEVPERM_WRITE)
		prot |= QCOM_SMMU_WRITE;

	poll_fault(d);
	/* The normal world must not have changed what parks the stream */
	res = qcom_smmu_verify(d->stream);
	if (res)
		return res;
	res = window_alloc(d, size, dev_addr);
	if (res)
		return res;
	res = qcom_smmu_map(d->stream, *dev_addr, pa, size, prot);
	if (res)
		window_free(d, *dev_addr);
	return res;
}

static TEE_Result unmap(uint32_t id, uint64_t dev_addr, size_t size)
{
	TEE_Result res = TEE_SUCCESS;

	if (id >= nr_devs || !devs[id].stream)
		return TEE_ERROR_BAD_PARAMETERS;
	poll_fault(devs + id);
	res = qcom_smmu_unmap(devs[id].stream, dev_addr, size);
	if (!res)
		window_free(devs + id, dev_addr);
	return res;
}

static TEE_Result info(uint32_t id, uint32_t *faults, uint32_t *syndrome,
		       uint64_t *addr)
{
	struct dev *d = devs + id;

	if (id >= nr_devs || !d->stream)
		return TEE_ERROR_BAD_PARAMETERS;
	poll_fault(d);
	*faults = d->faults;
	*syndrome = d->last_fsr;
	*addr = d->last_far;
	d->faults = 0;
	return TEE_SUCCESS;
}

static TEE_Result smmu_get_device(const char *path, uint32_t *id,
				  uint32_t *perm, uint32_t *use_cases,
				  uint32_t *read_use_cases)
{
	TEE_Result res = TEE_SUCCESS;

	mutex_lock(&devs_lock);
	res = get_device(path, id, perm, use_cases, read_use_cases);
	mutex_unlock(&devs_lock);
	return res;
}

static TEE_Result smmu_map(uint32_t id, paddr_t pa, size_t size, uint32_t perm,
			   uint64_t *dev_addr)
{
	TEE_Result res = TEE_SUCCESS;

	mutex_lock(&devs_lock);
	res = map(id, pa, size, perm, dev_addr);
	mutex_unlock(&devs_lock);
	return res;
}

static TEE_Result smmu_unmap(uint32_t id, uint64_t dev_addr, size_t size)
{
	TEE_Result res = TEE_SUCCESS;

	mutex_lock(&devs_lock);
	res = unmap(id, dev_addr, size);
	mutex_unlock(&devs_lock);
	return res;
}

static TEE_Result smmu_info(uint32_t id, uint32_t *faults, uint32_t *syndrome,
			    uint64_t *addr)
{
	TEE_Result res = TEE_SUCCESS;

	mutex_lock(&devs_lock);
	res = info(id, faults, syndrome, addr);
	mutex_unlock(&devs_lock);
	return res;
}

static const struct devperm_backend smmu_backend = {
	.get_device = smmu_get_device,
	.allow = smmu_allow,
	.map = smmu_map,
	.unmap = smmu_unmap,
	.info = smmu_info,
};

/*
 * The kernel's binding: a reserved-memory child with
 * "iommu-addresses = <&device address size>, ..." names device addresses
 * the device must not use.
 */
static void read_holes(const void *fdt)
{
	int rmem = fdt_path_offset(fdt, "/reserved-memory");
	int node = 0;

	if (rmem < 0)
		return;
	fdt_for_each_subnode(node, fdt, rmem) {
		const fdt32_t *c = NULL;
		int len = 0;
		int h = 0;

		c = fdt_getprop(fdt, node, "iommu-addresses", &len);
		for (; c && len >= 5 * 4; c += 5, len -= 5 * 4) {
			int target = fdt_node_offset_by_phandle(fdt,
							fdt32_to_cpu(c[0]));
			uint64_t a = ((uint64_t)fdt32_to_cpu(c[1]) << 32) |
				     fdt32_to_cpu(c[2]);
			uint64_t s = ((uint64_t)fdt32_to_cpu(c[3]) << 32) |
				     fdt32_to_cpu(c[4]);
			size_t i = 0;

			for (i = 0; i < nr_devs; i++) {
				if (devs[i].node != target)
					continue;
				for (h = 0; h < MAX_HOLES; h++)
					if (!devs[i].holes[h].end)
						break;
				if (h < MAX_HOLES && a + s > a)
					devs[i].holes[h] = (struct extent){
						.start = a, .end = a + s,
					};
				else
					EMSG("qcom-smmu: too many ranges");
			}
		}
	}
}

/*
 * Report every stream match claimed at boot, as programmed, so that the
 * hypervisor finds exactly the groups OP-TEE parked. A stream that cannot
 * be reported stays claimed: the hypervisor then finds a secure group it
 * was not told about and refuses the SMMU.
 */
static void report_streams(paddr_t pa, struct qcom_smmu_stream_desc *desc,
			   size_t nr_dev, size_t nr)
{
	TEE_Result res = TEE_SUCCESS;
	unsigned int n = 0;
	size_t i = 0;

	if (!IS_ENABLED(CFG_PROT_STREAMS))
		return;
	for (i = 0; i < nr; i++) {
		for (n = 0; n < desc[i].nr_smr; n++) {
			res = prot_stream_add(pa, desc[i].smr[n] & 0xffff,
					      desc[i].smr[n] >> 16,
					      i < nr_dev ? PROT_STREAM_DEVICE :
							   PROT_STREAM_FIRMWARE);
			if (res)
				EMSG("qcom-smmu: %#"PRIxPA": SMR %#"PRIx32" not reported: %#"PRIx32,
				     pa, desc[i].smr[n], res);
		}
	}
}

/*
 * The device streams of one SMMU, and directly above them the firmware
 * streams other drivers own there
 */
static TEE_Result claim_smmu(void *fdt, int smmu_node, vaddr_t base,
			     size_t pool_pages, bool publish)
{
	struct qcom_smmu_stream_desc desc[2 * MAX_DEVS] = { };
	size_t idx[MAX_DEVS] = { };
	struct qcom_smmu *smmu = NULL;
	TEE_Result res = TEE_SUCCESS;
	size_t nr_fw = 0;
	size_t n = 0;
	size_t i = 0;

	for (i = 0; i < nr_devs; i++) {
		if (devs[i].smmu_node != smmu_node)
			continue;
		desc[n].smr[0] = devs[i].smr;
		desc[n].nr_smr = 1;
		idx[n++] = i;
	}
	nr_fw = qcom_smmu_plat_fw_streams(fdt_reg_base_address(fdt, smmu_node),
					  desc + n, ARRAY_SIZE(desc) - n);
	res = qcom_smmu_probe(base, CFG_QCOM_SMMU_VMID_FIRST, desc, n + nr_fw,
			      pool_pages, &smmu);
	if (res) {
		/* Every device of this SMMU then fails GET_DEVICE */
		EMSG("qcom-smmu: %#"PRIxPA": streams not claimed: %#"PRIx32,
		     fdt_reg_base_address(fdt, smmu_node), res);
		return res;
	}
	for (i = 0; i < n; i++)
		devs[idx[i]].stream = qcom_smmu_get_stream(smmu, i);
	if (publish && qcom_smmu_publish(smmu))
		EMSG("qcom-smmu: %#"PRIxPA": slice not published",
		     fdt_reg_base_address(fdt, smmu_node));
	if (publish)
		report_streams(fdt_reg_base_address(fdt, smmu_node), desc, n,
			       n + nr_fw);
	if (nr_fw)
		qcom_smmu_plat_fw_claimed(fdt_reg_base_address(fdt, smmu_node),
					  smmu, n);
	return TEE_SUCCESS;
}

static void probe_smmu(void *fdt, int smmu_node)
{
	vaddr_t base = 0;
	size_t size = 0;

	if (dt_map_dev(fdt, smmu_node, &base, &size, DT_MAP_NON_SECURE)) {
		EMSG("qcom-smmu: cannot map the SMMU");
		return;
	}
	claim_smmu(fdt, smmu_node, base, POOL_PAGES, true);
}

#ifdef CFG_QCOM_GPU_SECURE_STREAM
static bool late_smmu(const void *fdt, int smmu_node)
{
	if (!fdt_getprop(fdt, smmu_node, "qcom,late-claim", NULL))
		return false;
	if (late_node >= 0 && late_node != smmu_node) {
		EMSG("qcom-smmu: one late SMMU only");
		return true;
	}
	late_node = smmu_node;
	return true;
}

/*
 * The first call claims the streams of the late SMMU at @pa. They are not
 * published since the hypervisor does not own that SMMU. Later calls
 * program them again: the host SMMU driver resets every group and bank
 * when the SMMU resumes, so unlike partition rule 2 the stream is rebound
 * on each start, and the kernel starts the zap shader on every GPU init.
 * The SMMU is mapped non-secure like apps_smmu: the driver uses the
 * non-secure programming interface. Its registers are reachable only
 * while the GPU is powered, so callers hold it on.
 */
static TEE_Result late_claim(paddr_t pa)
{
	void *fdt = get_embedded_dt();
	TEE_Result res = TEE_SUCCESS;
	unsigned int intact = 0;
	size_t size = 0;
	vaddr_t va = 0;
	size_t i = 0;

	if (!fdt || late_node < 0 ||
	    fdt_reg_base_address(fdt, late_node) != pa)
		return TEE_ERROR_ITEM_NOT_FOUND;

	if (!late_claimed) {
		size = fdt_reg_size(fdt, late_node);
		if (size == DT_INFO_INVALID_REG_SIZE)
			return TEE_ERROR_BAD_PARAMETERS;
		va = (vaddr_t)core_mmu_add_mapping(MEM_AREA_IO_NSEC, pa, size);
		if (!va)
			return TEE_ERROR_GENERIC;
		res = claim_smmu(fdt, late_node, va, LATE_POOL_PAGES, false);
		if (!res)
			late_claimed = true;
		return res;
	}

	for (i = 0; i < nr_devs; i++) {
		if (devs[i].smmu_node != late_node || !devs[i].stream)
			continue;
		res = qcom_smmu_rearm(devs[i].stream, &intact);
		if (res)
			return res;
	}
	return TEE_SUCCESS;
}

TEE_Result qcom_smmu_devperm_late_claim(paddr_t pa)
{
	TEE_Result res = TEE_SUCCESS;

	mutex_lock(&devs_lock);
	res = late_claim(pa);
	mutex_unlock(&devs_lock);
	return res;
}
#else
static bool late_smmu(const void *fdt __unused, int smmu_node __unused)
{
	return false;
}
#endif

/*
 * "qcom,iova-window = <start size>" (two cells each) replaces the 32-bit
 * default window: the GPU's protected buffers must sit at addresses of its
 * user address space, inside the range the kernel makes trusted
 */
static void iova_window(const void *fdt, int node, struct dev *d)
{
	const fdt32_t *c = NULL;
	uint64_t start = 0;
	uint64_t size = 0;
	int len = 0;

	c = fdt_getprop(fdt, node, "qcom,iova-window", &len);
	if (!c)
		return;
	if (len != 4 * 4) {
		EMSG("qcom-smmu: qcom,iova-window: need 4 cells");
		return;
	}
	start = ((uint64_t)fdt32_to_cpu(c[0]) << 32) | fdt32_to_cpu(c[1]);
	size = ((uint64_t)fdt32_to_cpu(c[2]) << 32) | fdt32_to_cpu(c[3]);
	if (!size || start + size < start ||
	    !IS_ALIGNED(start | size, SMALL_PAGE_SIZE) ||
	    start + size > BIT64(36)) {
		EMSG("qcom-smmu: qcom,iova-window: bad window");
		return;
	}
	d->win_start = start;
	d->win_end = start + size;
}

static TEE_Result qcom_smmu_devperm_init(void)
{
	void *fdt = get_embedded_dt();
	char path[128] = { };
	int node = -1;
	int depth = 0;
	size_t i = 0;
	size_t j = 0;

	if (!fdt)
		return TEE_SUCCESS;

	for (node = fdt_next_node(fdt, -1, &depth); node >= 0;
	     node = fdt_next_node(fdt, node, &depth)) {
		const fdt32_t *c = NULL;
		struct dev *d = devs + nr_devs;
		int len = 0;

		if (!fdt_getprop(fdt, node, "iommu-protected", NULL))
			continue;
		c = fdt_getprop(fdt, node, "iommus", &len);
		if (fdt_get_path(fdt, node, path, sizeof(path)) ||
		    !c || len != 3 * 4 || nr_devs == MAX_DEVS) {
			EMSG("qcom-smmu: %s: need one iommus entry, 2 cells",
			     path);
			continue;
		}
		*d = (struct dev){
			.node = node,
			.smmu_node = fdt_node_offset_by_phandle(fdt,
							fdt32_to_cpu(c[0])),
			.smr = SHIFT_U32(fdt32_to_cpu(c[2]), 16) |
			       fdt32_to_cpu(c[1]),
			.policy = find_policy(path),
			.win_start = DEFAULT_START,
			.win_end = DEFAULT_END,
		};
		if (d->smmu_node < 0)
			continue;
		iova_window(fdt, node, d);
		if (!d->policy)
			IMSG("qcom-smmu: %s: no policy, no grants", path);
		nr_devs++;
	}
	read_holes(fdt);

	for (i = 0; i < nr_devs; i++) {
		for (j = 0; j < i; j++)
			if (devs[j].smmu_node == devs[i].smmu_node)
				break;
		if (j == i && !late_smmu(fdt, devs[i].smmu_node))
			probe_smmu(fdt, devs[i].smmu_node);
	}

	if (nr_devs && devperm_register_backend(&smmu_backend))
		EMSG("qcom-smmu: another device permissions backend");
	return TEE_SUCCESS;
}
driver_init(qcom_smmu_devperm_init);
