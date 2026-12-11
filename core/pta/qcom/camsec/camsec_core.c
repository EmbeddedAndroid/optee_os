// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * Camera content protection: per-session state behind the camsec PTA.
 * No locking and no OP-TEE services here, so it also builds for the host
 * unit test; the caller holds its lock around every call.
 */

#include <stddef.h>

#include "camsec_core.h"

#define CSID_SEC_TPG_DISABLE	0x1u
#define CSID_SEC_MASK_RESET	0x7fffffu
#define CSID_SEC_MASK_PHY_SEL	0xffffu

static unsigned int single_csid(const struct camsec_hw *hw, uint32_t mask)
{
	unsigned int n = 0;

	if (!mask || mask & (mask - 1))
		return CAMSEC_MAX_CSID;
	while (!(mask & 1)) {
		mask >>= 1;
		n++;
	}
	return n < hw->plat->ncsid ? n : CAMSEC_MAX_CSID;
}

static void icp_set(const struct camsec_hw *hw, bool on, uint32_t ipe_open)
{
	const struct camsec_plat *p = hw->plat;

	hw->wr(hw->ctx, p->ofe_cp, on ? p->ofe_cp_secure : 0);
	hw->wr(hw->ctx, p->ipe_cp, on ? p->ipe_cp_secure & ~ipe_open : 0);
}

static void csid_set(const struct camsec_hw *hw, unsigned int n, bool on,
		     uint32_t phy)
{
	const struct camsec_plat *p = hw->plat;
	uint32_t lanes_open = CSID_SEC_MASK_RESET & ~CSID_SEC_MASK_PHY_SEL;

	/* Only the sensor's PHY may feed the CSID while it is secure */
	if (on) {
		hw->wr(hw->ctx, p->csid_sec[n], CSID_SEC_TPG_DISABLE);
		hw->wr(hw->ctx, p->csid_sec[n] + 4, lanes_open | phy);
	}
	hw->wr(hw->ctx, p->csid_dom[n], on ? p->csid_dom_secure[0] : 0);
	hw->wr(hw->ctx, p->csid_dom[n] + 4, on ? p->csid_dom_secure[1] : 0);
	hw->wr(hw->ctx, p->tfe_cp[n], on ? p->tfe_cp_secure : 0);
	if (!on) {
		hw->wr(hw->ctx, p->csid_sec[n] + 4, CSID_SEC_MASK_RESET);
		hw->wr(hw->ctx, p->csid_sec[n], 0);
	}
}

TEE_Result camsec_protect(struct camsec_state *s, const struct camsec_hw *hw,
			  uint32_t csid_mask, uint32_t vc, uint32_t lanes,
			  uint32_t fresh, uint32_t *token)
{
	unsigned int n = single_csid(hw, csid_mask);
	uint32_t phy = lanes & CAMSEC_LANES_PHY;
	struct camsec_csid *c = NULL;
	unsigned int i = 0;

	if (n >= CAMSEC_MAX_CSID || lanes & ~CAMSEC_LANES_VALID || !phy ||
	    phy & (phy - 1))
		return TEE_ERROR_BAD_PARAMETERS;
	c = &s->csid[n];
	if (c->token)
		return TEE_ERROR_BUSY;
	if (!hw->powered(hw->ctx))
		return TEE_ERROR_BAD_STATE;

	/* A token is never 0 and never the token of another held CSID */
	for (i = 0; i < CAMSEC_MAX_CSID; i++)
		if (!fresh || s->csid[i].token == fresh)
			return TEE_ERROR_BAD_PARAMETERS;
	c->token = fresh;
	c->lanes = lanes;
	c->vc = vc;
	c->epoch++;
	if (!s->icp_users++) {
		s->icp_owner = c->token;
		s->ipe_open = 0;
		icp_set(hw, true, 0);
	}
	csid_set(hw, n, true, phy);
	*token = c->token;
	return TEE_SUCCESS;
}

TEE_Result camsec_unprotect(struct camsec_state *s, const struct camsec_hw *hw,
			    uint32_t csid_mask, uint32_t token)
{
	unsigned int n = single_csid(hw, csid_mask);
	struct camsec_csid *c = NULL;

	if (n >= CAMSEC_MAX_CSID)
		return TEE_ERROR_BAD_PARAMETERS;
	c = &s->csid[n];
	if (!c->token || c->token != token)
		return TEE_ERROR_ACCESS_DENIED;
	if (!hw->powered(hw->ctx))
		return TEE_ERROR_BAD_STATE;

	csid_set(hw, n, false, 0);
	if (!--s->icp_users) {
		icp_set(hw, false, 0);
		s->icp_owner = 0;
		s->ipe_open = 0;
	} else if (s->icp_owner == token) {
		/* The ports go back to protected for the sessions left */
		s->icp_owner = 0;
		s->ipe_open = 0;
		icp_set(hw, true, 0);
	}
	c->token = 0;
	c->lanes = 0;
	c->vc = 0;
	c->epoch++;
	return TEE_SUCCESS;
}

TEE_Result camsec_ipe_ports(struct camsec_state *s, const struct camsec_hw *hw,
			    bool protect, uint32_t token, const uint32_t *port,
			    unsigned int nport)
{
	const struct camsec_plat *p = hw->plat;
	uint32_t bits = 0;
	unsigned int i = 0;
	unsigned int j = 0;

	if (!token || token != s->icp_owner)
		return TEE_ERROR_ACCESS_DENIED;
	if (!nport || nport > CAMSEC_MAX_PORTS)
		return TEE_ERROR_BAD_PARAMETERS;
	for (i = 0; i < nport; i++) {
		for (j = 0; j < p->nipe_ports; j++)
			if (p->ipe_port[j].port == port[i])
				break;
		if (j == p->nipe_ports)
			return TEE_ERROR_NOT_SUPPORTED;
		bits |= 1u << p->ipe_port[j].bit;
	}
	if (!hw->powered(hw->ctx))
		return TEE_ERROR_BAD_STATE;
	if (protect)
		s->ipe_open &= ~bits;
	else
		s->ipe_open |= bits;
	icp_set(hw, true, s->ipe_open);
	return TEE_SUCCESS;
}

TEE_Result camsec_csid_state(const struct camsec_state *s,
			     const struct camsec_hw *hw, uint32_t csid,
			     struct camsec_csid *out)
{
	if (csid >= hw->plat->ncsid)
		return TEE_ERROR_BAD_PARAMETERS;
	*out = s->csid[csid];
	/* The token is the owner's, never shown */
	out->token = !!out->token;
	return TEE_SUCCESS;
}
