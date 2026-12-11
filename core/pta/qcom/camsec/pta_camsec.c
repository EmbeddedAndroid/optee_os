// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * Camera content protection PTA (pta_qcom_camsec.h): the camera driver
 * protects a sensor's path and the offline blocks' outputs; TAs read the
 * protection state. Register values come from the platform table, never
 * from the caller.
 */

#include <crypto/crypto.h>
#include <inttypes.h>
#include <io.h>
#include <kernel/delay.h>
#include <kernel/mutex.h>
#include <kernel/pseudo_ta.h>
#include <kernel/tee_ta_manager.h>
#include <kernel/ts_manager.h>
#include <mm/core_memprot.h>
#include <pta_qcom_camsec.h>
#include <malloc.h>
#include <string.h>
#include <tee_api_defines.h>
#include <trace.h>
#include <util.h>

#include "camsec_cci.h"
#include "camsec_core.h"

#define PTA_NAME		"camsec.pta"

#if defined(PLATFORM_FLAVOR_eliza)
#define CAM_TOP_SEC_BASE	0x0ac00000
#define CAM_TOP_SEC_SIZE	0x1000
#define CSID_DOM_SIZE		0x1000
/*
 * Camera clock controller: a camera security register of an unclocked or
 * collapsed block never answers and hangs the SoC, so the PTA reads the
 * top GDSC and AHB clock and the CSID clock first.
 */
#define CAMCC_BASE		0x0ade0000
#define CAMCC_SIZE		0x20000
#define CAMCC_CCI0_CBCR		0x11284
#define CAMCC_CCI1_CBCR		0x112a0
#define CAMCC_CSID_CMD_RCGR	0x112c0
#define CAMCC_CSID_CBCR		0x112d8
#define CAMCC_TITAN_TOP_GDSCR	0x1134c
#define CAMCC_TOP_AHB_CBCR	0x113ac
#define CBCR_CLK_OFF		BIT(31)
#define RCGR_ROOT_OFF		BIT(31)
#define GDSCR_PWR_ON		BIT(31)
#define CCI0_BASE		0x0ac7b000
#define CCI1_BASE		0x0ac7c000
#define CCI_SIZE		0x1000

register_phys_mem(MEM_AREA_IO_SEC, CAM_TOP_SEC_BASE, CAM_TOP_SEC_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, 0x0ad26000, CSID_DOM_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, 0x0ad29000, CSID_DOM_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, 0x0ad2c000, CSID_DOM_SIZE);
register_phys_mem(MEM_AREA_IO_NSEC, CAMCC_BASE, CAMCC_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, CCI0_BASE, CCI_SIZE);
register_phys_mem(MEM_AREA_IO_SEC, CCI1_BASE, CCI_SIZE);

/*
 * The full CSIDs 0 to 2 and their TFEs. CSID domain 16 is secure, one
 * 5-bit field per path (PPP0, IPP1, IPP0; RDI3..0). Each CSID's CSI2_RX
 * secure block (TPG disable, PHY and lane mask) is at +0xc. The TFE, OFE
 * and IPE values protect every pixel output and leave the STATS ones (and the
 * TFE's PDAF_3) normal, so 3A keeps running in Linux.
 */
static const struct camsec_plat plat = {
	.ncsid = 3,
	.csid_dom = { 0x0ad26000, 0x0ad29000, 0x0ad2c000 },
	.csid_dom_secure = { 0x10001010, 0x10101010 },
	.csid_sec = { 0x0ad2600c, 0x0ad2900c, 0x0ad2c00c },
	.tfe_cp = { CAM_TOP_SEC_BASE + 0x64, CAM_TOP_SEC_BASE + 0x68,
		    CAM_TOP_SEC_BASE + 0x6c },
	.tfe_cp_secure = 0x87b801ff,
	.ofe_cp = CAM_TOP_SEC_BASE + 0x5c,
	.ofe_cp_secure = 0x8086bcff,
	.ipe_cp = CAM_TOP_SEC_BASE + 0x10,
	.ipe_cp_secure = 0x8001cdff,
	/* The IPE display ports' bits are not described: none may be opened */
	.nipe_ports = 0,
};

static uint32_t camcc_read(uint32_t off)
{
	return io_read32((vaddr_t)phys_to_virt(CAMCC_BASE + off,
					       MEM_AREA_IO_NSEC, 4));
}

static bool hw_powered(void *ctx __unused)
{
	if (!(camcc_read(CAMCC_TITAN_TOP_GDSCR) & GDSCR_PWR_ON) ||
	    camcc_read(CAMCC_TOP_AHB_CBCR) & CBCR_CLK_OFF)
		return false;
	return !(camcc_read(CAMCC_CSID_CMD_RCGR) & RCGR_ROOT_OFF ||
		 camcc_read(CAMCC_CSID_CBCR) & CBCR_CLK_OFF);
}

static bool cci_powered(void *ctx __unused, unsigned int cci)
{
	uint32_t cbcr = cci ? CAMCC_CCI1_CBCR : CAMCC_CCI0_CBCR;

	return camcc_read(CAMCC_TITAN_TOP_GDSCR) & GDSCR_PWR_ON &&
	       !(camcc_read(CAMCC_TOP_AHB_CBCR) & CBCR_CLK_OFF) &&
	       !(camcc_read(cbcr) & CBCR_CLK_OFF);
}

#define CCI_BASES	{ CCI0_BASE, CCI1_BASE }
#define CCI_COUNT	2

#ifdef CFG_QCOM_CAMSEC_CCI_MTP
/*
 * Eliza MTP: what each sensor's CamX driver writes per frame in its
 * non-HDR modes (exposure, gains, frame length, white balance, group
 * hold, MIPI CCS map plus its own registers), the streaming control and
 * turning a test pattern off
 */
static const struct camsec_cci_range imx858_aec[] = {
	{ 0x0100, 0x0100 },	/* mode_select */
	{ 0x0104, 0x0104 },	/* grouped_parameter_hold */
	{ 0x0202, 0x0205 },	/* coarse integration time, analogue gain */
	{ 0x020e, 0x020f },	/* digital gain */
	{ 0x0340, 0x0341 },	/* frame_length_lines */
	{ 0x0600, 0x0601, .zero = true },	/* test_pattern_mode */
	{ 0x3010, 0x3010 },	/* fast mode transition */
};

static const struct camsec_cci_range imx766_aec[] = {
	{ 0x0100, 0x0100 },
	{ 0x0104, 0x0104 },
	{ 0x0202, 0x0205 },
	{ 0x020e, 0x020f },
	{ 0x0340, 0x0341 },
	{ 0x0600, 0x0601, .zero = true },
	{ 0x0b8e, 0x0b95 },	/* white balance gains */
	{ 0x3010, 0x3010 },	/* fast mode transition */
	{ 0x3036, 0x3036 },	/* pre-shutter mode */
	{ 0x3039, 0x303b },	/* pre-shutter length lines */
	{ 0x3128, 0x3128 },	/* integration time shift */
};

static const struct camsec_cci_range s5kjn1_aec[] = {
	{ 0x0100, 0x0100 },
	{ 0x0104, 0x0104 },
	{ 0x0202, 0x0205 },
	{ 0x020e, 0x020f },
	{ 0x0340, 0x0341 },
	{ 0x0600, 0x0601, .zero = true },
	{ 0x0702, 0x0702 },	/* frame length shift */
	{ 0x0704, 0x0704 },	/* integration time shift */
};

static const struct camsec_cci_range imx688_aec[] = {
	{ 0x0100, 0x0100 },
	{ 0x0104, 0x0104 },
	{ 0x0202, 0x0205 },
	{ 0x020e, 0x020f },
	{ 0x0340, 0x0341 },
	{ 0x0600, 0x0601, .zero = true },
	{ 0x3010, 0x3010 },	/* fast mode transition */
	{ 0x30a0, 0x30a0 },	/* integration time shift */
};

static const struct camsec_cci_sensor cci_sensors[] = {
	{ 0, 0, 0, 0x33, imx858_aec, ARRAY_SIZE(imx858_aec) },
	{ 1, 0, 1, 0x1a, imx766_aec, ARRAY_SIZE(imx766_aec) },
	{ 2, 1, 0, 0x56, s5kjn1_aec, ARRAY_SIZE(s5kjn1_aec) },
	{ 3, 1, 1, 0x1a, imx688_aec, ARRAY_SIZE(imx688_aec) },
};

#define CCI_SENSORS
#endif
#else
#error "camsec: no camera security register table for this platform"
#endif

static uint32_t hw_rd(void *ctx __unused, uint64_t pa)
{
	return io_read32((vaddr_t)phys_to_virt(pa, MEM_AREA_IO_SEC, 4));
}

static void hw_wr(void *ctx __unused, uint64_t pa, uint32_t val)
{
	io_write32((vaddr_t)phys_to_virt(pa, MEM_AREA_IO_SEC, 4), val);
}

static uint64_t hw_timeout(void *ctx __unused, uint32_t us)
{
	return timeout_init_us(us);
}

static bool hw_expired(void *ctx __unused, uint64_t t)
{
	return timeout_elapsed(t);
}

static const struct camsec_hw hw = {
	.plat = &plat,
	.wr = hw_wr,
	.powered = hw_powered,
};

static const struct camsec_cci_hw cci_hw = {
	.ncci = CCI_COUNT,
	.base = CCI_BASES,
	.rd = hw_rd,
	.wr = hw_wr,
	.powered = cci_powered,
#ifdef CCI_SENSORS
	.sensor = cci_sensors,
	.nsensor = ARRAY_SIZE(cci_sensors),
#endif
	/* Queue depths in words: the KMD's default, used on Eliza (v1.7) */
	.depth = { 128, 32 },
	.timeout = hw_timeout,
	.expired = hw_expired,
};

static struct camsec_cci_state cci_state;

static struct camsec_state state;
static struct mutex lock = MUTEX_INITIALIZER;

/* What one session protected: released when the session closes */
struct camsec_sess {
	uint32_t token[CAMSEC_MAX_CSID];
};

/* The login of this PTA session's client */
static uint32_t caller_login(void)
{
	return to_ta_session(ts_get_current_session())->clnt_id.login;
}

/* The CSI PHYs carrying a protected stream, from the protected CSIDs */
static uint32_t protected_phys(void)
{
	uint32_t phys = 0;
	size_t i = 0;

	for (i = 0; i < ARRAY_SIZE(state.csid); i++)
		if (state.csid[i].token)
			phys |= state.csid[i].lanes & CAMSEC_LANES_PHY;
	return phys;
}

static TEE_Result protect_sensor(struct camsec_sess *ss, uint32_t pt,
				 TEE_Param p[TEE_NUM_PARAMS])
{
	const uint32_t exp = TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_VALUE_INOUT);
	TEE_Result res = TEE_ERROR_GENERIC;
	bool protect = p[3].value.a;
	uint32_t fresh = 0;
	uint32_t token = 0;

	if (pt != exp || p[3].value.a > 1)
		return TEE_ERROR_BAD_PARAMETERS;
	if (protect) {
		if (crypto_rng_read(&fresh, sizeof(fresh)) || !fresh)
			return TEE_ERROR_GENERIC;
		mutex_lock(&lock);
		res = TEE_SUCCESS;
		/* With a sensor table, a protected stream's CCI is filtered */
		if (cci_hw.nsensor) {
			uint32_t phy = p[2].value.a & CAMSEC_LANES_PHY;

			if (!phy || phy & (phy - 1))
				res = TEE_ERROR_BAD_PARAMETERS;
			else
				res = camsec_cci_protect(&cci_hw, &cci_state,
							 __builtin_ctz(phy));
		}
		if (!res)
			res = camsec_protect(&state, &hw, p[0].value.a,
					     p[1].value.a, p[2].value.a, fresh,
					     &token);
		if (!res)
			ss->token[__builtin_ctz(p[0].value.a)] = token;
		mutex_unlock(&lock);
		p[3].value.a = res ? 0 : token;
	} else {
		mutex_lock(&lock);
		res = camsec_unprotect(&state, &hw, p[0].value.a,
				       p[3].value.b);
		if (!res)
			ss->token[__builtin_ctz(p[0].value.a)] = 0;
		mutex_unlock(&lock);
	}
	DMSG("protect %d csid %#"PRIx32" lanes %#"PRIx32": %#"PRIx32,
	     protect, p[0].value.a, p[2].value.a, res);
	return res;
}

static TEE_Result config_ports(uint32_t pt, TEE_Param p[TEE_NUM_PARAMS])
{
	const uint32_t exp = TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_MEMREF_INPUT,
					     TEE_PARAM_TYPE_NONE);
	uint32_t port[CAMSEC_MAX_PORTS] = { };
	size_t n = 0;
	TEE_Result res = TEE_ERROR_GENERIC;

	if (pt != exp || p[1].value.a > 1)
		return TEE_ERROR_BAD_PARAMETERS;
	/* Only IPE ports may be switched; OFE outputs stay protected */
	if (p[0].value.a != PTA_QCOM_CAMSEC_HW_IPE || p[0].value.b != 1)
		return TEE_ERROR_NOT_SUPPORTED;
	n = p[2].memref.size / sizeof(uint32_t);
	if (!n || n > CAMSEC_MAX_PORTS ||
	    p[2].memref.size != n * sizeof(uint32_t))
		return TEE_ERROR_BAD_PARAMETERS;
	memcpy(port, p[2].memref.buffer, p[2].memref.size);

	mutex_lock(&lock);
	res = camsec_ipe_ports(&state, &hw, p[1].value.a, p[1].value.b, port,
			       n);
	mutex_unlock(&lock);
	return res;
}

static TEE_Result csid_state(uint32_t pt, TEE_Param p[TEE_NUM_PARAMS])
{
	const uint32_t exp = TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_VALUE_OUTPUT,
					     TEE_PARAM_TYPE_VALUE_OUTPUT,
					     TEE_PARAM_TYPE_NONE);
	const uint32_t exp_cci = TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT,
						 TEE_PARAM_TYPE_VALUE_OUTPUT,
						 TEE_PARAM_TYPE_VALUE_OUTPUT,
						 TEE_PARAM_TYPE_VALUE_OUTPUT);
	struct camsec_csid c = { };
	TEE_Result res = TEE_ERROR_GENERIC;
	uint32_t phy = 0;

	if (pt != exp && pt != exp_cci)
		return TEE_ERROR_BAD_PARAMETERS;
	mutex_lock(&lock);
	res = camsec_csid_state(&state, &hw, p[0].value.a, &c);
	mutex_unlock(&lock);
	if (res)
		return res;
	p[1].value.a = c.token;
	p[1].value.b = c.epoch;
	p[2].value.a = c.lanes;
	p[2].value.b = c.vc;
	if (pt == exp_cci) {
		phy = c.lanes & CAMSEC_LANES_PHY;
		p[3].value.a = c.token && phy && !(phy & (phy - 1)) &&
			       camsec_cci_filtered(&cci_hw,
						   __builtin_ctz(phy));
		p[3].value.b = 0;
	}
	return TEE_SUCCESS;
}

static TEE_Result cci_io(uint32_t pt, TEE_Param p[TEE_NUM_PARAMS])
{
	const uint32_t exp = TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_MEMREF_INOUT,
					     TEE_PARAM_TYPE_NONE,
					     TEE_PARAM_TYPE_NONE);
	struct pta_qcom_camsec_cci_op op[PTA_QCOM_CAMSEC_CCI_MAX_OPS] = { };
	size_t sz = 0;
	TEE_Result res = TEE_ERROR_GENERIC;

	if (pt != exp)
		return TEE_ERROR_BAD_PARAMETERS;
	sz = p[1].memref.size;
	if (!sz || sz > sizeof(op) || sz % sizeof(op[0]))
		return TEE_ERROR_BAD_PARAMETERS;
	/* Work on a copy: the normal world can change its buffer meanwhile */
	memcpy(op, p[1].memref.buffer, sz);
	mutex_lock(&lock);
	res = camsec_cci_io(&cci_hw, &cci_state, protected_phys(),
			    reg_pair_to_64(p[0].value.b, p[0].value.a), op,
			    sz / sizeof(op[0]));
	mutex_unlock(&lock);
	if (!res)
		memcpy(p[1].memref.buffer, op, sz);
	return res;
}

static TEE_Result open_session(uint32_t pt __unused,
			       TEE_Param p[TEE_NUM_PARAMS] __unused,
			       void **sess)
{
	uint32_t login = caller_login();
	struct camsec_sess *ss = NULL;

	if (login != TEE_LOGIN_REE_KERNEL && login != TEE_LOGIN_TRUSTED_APP)
		return TEE_ERROR_ACCESS_DENIED;
	ss = calloc(1, sizeof(*ss));
	if (!ss)
		return TEE_ERROR_OUT_OF_MEMORY;
	*sess = ss;
	return TEE_SUCCESS;
}

/*
 * A camera driver that goes away with CSIDs still protected leaves them
 * to nobody: unprotect them here. If the camera is not clocked any more
 * the registers cannot be written; the CSID stays owned and is reported
 * protected, so nothing trusts a path that was never cleanly ended.
 */
static void close_session(void *sess)
{
	struct camsec_sess *ss = sess;
	unsigned int n = 0;

	mutex_lock(&lock);
	for (n = 0; n < CAMSEC_MAX_CSID; n++)
		if (ss->token[n] &&
		    camsec_unprotect(&state, &hw, BIT(n), ss->token[n]))
			EMSG("camsec: CSID %u left protected at close", n);
	mutex_unlock(&lock);
	free(ss);
}

static TEE_Result invoke_command(void *sess, uint32_t cmd,
				 uint32_t pt, TEE_Param p[TEE_NUM_PARAMS])
{
	/* A TA only reads the state; the camera driver drives the path */
	if (cmd != PTA_QCOM_CAMSEC_STATE &&
	    caller_login() != TEE_LOGIN_REE_KERNEL)
		return TEE_ERROR_ACCESS_DENIED;

	switch (cmd) {
	case PTA_QCOM_CAMSEC_PROTECT_SENSOR:
		return protect_sensor(sess, pt, p);
	case PTA_QCOM_CAMSEC_CONFIG_PORTS:
		return config_ports(pt, p);
	case PTA_QCOM_CAMSEC_STATE:
		return csid_state(pt, p);
	case PTA_QCOM_CAMSEC_CCI_IO:
		return cci_io(pt, p);
	default:
		return TEE_ERROR_NOT_IMPLEMENTED;
	}
}

pseudo_ta_register(.uuid = PTA_QCOM_CAMSEC_UUID, .name = PTA_NAME,
		   .flags = PTA_DEFAULT_FLAGS | TA_FLAG_CONCURRENT,
		   .open_session_entry_point = open_session,
		   .close_session_entry_point = close_session,
		   .invoke_command_entry_point = invoke_command);
