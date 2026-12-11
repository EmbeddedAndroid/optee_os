/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */
#ifndef __CAMSEC_CORE_H
#define __CAMSEC_CORE_H

#include <stdbool.h>
#include <stdint.h>
#include <tee_api_types.h>

#define CAMSEC_MAX_CSID		5
#define CAMSEC_MAX_PORTS	16
/*
 * The driver's PHY lane selection mask: the PHY (one bit), C-PHY lanes,
 * D-PHY lanes
 */
#define CAMSEC_LANES_PHY	0xffu
#define CAMSEC_LANES_VALID	(CAMSEC_LANES_PHY | 0x70000u | 0xf000000u)

/* Where a platform keeps its camera security registers, and their values */
struct camsec_plat {
	/* CSIDs that can carry a protected stream */
	unsigned int ncsid;
	/* DOMAIN_ID_CFG0 of each CSID, CFG1 at +4 */
	uint64_t csid_dom[CAMSEC_MAX_CSID];
	uint32_t csid_dom_secure[2];
	/* CSI2_RX_SECURE_CFG0 of each CSID, SECURE_MASK_CFG0 at +4 */
	uint64_t csid_sec[CAMSEC_MAX_CSID];
	/* CP_MAPPING_CTRL of the CSID's TFE */
	uint64_t tfe_cp[CAMSEC_MAX_CSID];
	uint32_t tfe_cp_secure;
	uint64_t ofe_cp, ipe_cp;
	uint32_t ofe_cp_secure, ipe_cp_secure;
	/* IPE port id -> CP_MAPPING_CTRL bit of the ports that may be opened */
	unsigned int nipe_ports;
	struct { uint32_t port, bit; } ipe_port[CAMSEC_MAX_PORTS];
};

struct camsec_hw {
	const struct camsec_plat *plat;
	void (*wr)(void *ctx, uint64_t pa, uint32_t val);
	/* Whether the camera blocks answer register accesses now */
	bool (*powered)(void *ctx);
	void *ctx;
};

struct camsec_csid {
	uint32_t token;		/* 0: not protected */
	uint32_t epoch;
	uint32_t lanes, vc;
};

struct camsec_state {
	struct camsec_csid csid[CAMSEC_MAX_CSID];
	/* Protected sessions: OFE/IPE outputs are protected while > 0 */
	unsigned int icp_users;
	/* Token of the session that may switch IPE ports */
	uint32_t icp_owner;
	/* IPE CP_MAPPING_CTRL bits made non-protected */
	uint32_t ipe_open;
};

/* fresh: a random token for the new owner, never 0 */
TEE_Result camsec_protect(struct camsec_state *s, const struct camsec_hw *hw,
			  uint32_t csid_mask, uint32_t vc, uint32_t lanes,
			  uint32_t fresh, uint32_t *token);
TEE_Result camsec_unprotect(struct camsec_state *s, const struct camsec_hw *hw,
			    uint32_t csid_mask, uint32_t token);
TEE_Result camsec_ipe_ports(struct camsec_state *s, const struct camsec_hw *hw,
			    bool protect, uint32_t token, const uint32_t *port,
			    unsigned int nport);
TEE_Result camsec_csid_state(const struct camsec_state *s,
			     const struct camsec_hw *hw, uint32_t csid,
			     struct camsec_csid *out);

#endif /* __CAMSEC_CORE_H */
