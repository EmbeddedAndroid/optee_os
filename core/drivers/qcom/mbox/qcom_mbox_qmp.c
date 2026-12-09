// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * QMP mailbox controller, the end that does not own the descriptor.
 *
 * The remote owns an area of memory shared with us and writes its layout:
 *
 *   0x00  magic "MAIL"
 *   0x04  version
 *   0x08  features
 *   0x0c  endpoint of the remote
 *   0x24  our endpoint
 *
 * An endpoint is six words: link state, link state ack, channel state,
 * channel state ack, mailbox size, mailbox offset from the descriptor. Each
 * side writes its own states and the acks in the endpoint of the other side.
 * A mailbox is a length word followed by the message; the sender writes the
 * message, then the length, and the receiver clears the length once it has
 * read the message.
 */

#include <arm.h>
#include <drivers/mailbox_controller.h>
#include <drivers/qcom/mbox/qcom_mbox.h>
#include <inttypes.h>
#include <io.h>
#include <kernel/delay.h>
#include <kernel/panic.h>
#include <string.h>
#include <tee_api_types.h>
#include <trace.h>
#include <util.h>

#include "qcom_mbox_qmp.h"

#define QMP_MAGIC			0x4d41494cU
#define QMP_VERSION			1U

#define QMP_DESC_MAGIC			0x00
#define QMP_DESC_VERSION		0x04
#define QMP_DESC_FEATURES		0x08
#define QMP_DESC_REMOTE_EP		0x0c
#define QMP_DESC_LOCAL_EP		0x24
/* The mailboxes start at or after the end of the descriptor */
#define QMP_DESC_SIZE			0xbcU

#define QMP_EP_LINK_STATE		0x00
#define QMP_EP_LINK_STATE_ACK		0x04
#define QMP_EP_CH_STATE			0x08
#define QMP_EP_CH_STATE_ACK		0x0c
#define QMP_EP_MBOX_SIZE		0x10
#define QMP_EP_MBOX_OFFSET		0x14

/* Link up and channel connected, link down and channel disconnected */
#define QMP_STATE_UP			0x0000ffffU
#define QMP_STATE_DOWN			0xffff0000U

#define QMP_MBOX_LEN			0x00
#define QMP_MBOX_DATA			0x04

#define QMP_CONNECT_TIMEOUT_US		1000000U
#define QMP_CONNECT_POLL_US		100U

static struct qcom_mbox_qmp_priv *chan_to_priv(const struct mbox_chan *chan)
{
	return container_of(chan, struct qcom_mbox_qmp_priv, chan);
}

static vaddr_t local_ep(const struct qcom_mbox_qmp_priv *priv)
{
	return priv->cfg->desc_base + QMP_DESC_LOCAL_EP;
}

static vaddr_t remote_ep(const struct qcom_mbox_qmp_priv *priv)
{
	return priv->cfg->desc_base + QMP_DESC_REMOTE_EP;
}

static void qmp_notify(const struct qcom_mbox_qmp_priv *priv)
{
	/* The remote must see our writes when it takes the interrupt */
	dsb();
	if (priv->cfg->signal_reg)
		io_write32(priv->cfg->signal_reg, priv->cfg->signal_value);
}

static bool state_is_valid(uint32_t state)
{
	return state == QMP_STATE_UP || state == QMP_STATE_DOWN;
}

/* Acknowledge the states of the remote. Return true if an ack changed. */
static bool qmp_ack_remote(const struct qcom_mbox_qmp_priv *priv)
{
	vaddr_t ep = remote_ep(priv);
	bool changed = false;
	uint32_t state = 0;

	state = io_read32(ep + QMP_EP_LINK_STATE);
	if (state_is_valid(state) &&
	    io_read32(ep + QMP_EP_LINK_STATE_ACK) != state) {
		io_write32(ep + QMP_EP_LINK_STATE_ACK, state);
		changed = true;
	}

	state = io_read32(ep + QMP_EP_CH_STATE);
	if (state_is_valid(state) &&
	    io_read32(ep + QMP_EP_CH_STATE_ACK) != state) {
		io_write32(ep + QMP_EP_CH_STATE_ACK, state);
		changed = true;
	}

	return changed;
}

static bool mbox_fits(const struct qcom_mbox_qmp_config *cfg, uint32_t offs,
		      uint32_t size)
{
	return size > QMP_MBOX_DATA && offs >= QMP_DESC_SIZE &&
	       IS_ALIGNED(offs, sizeof(uint32_t)) && offs <= cfg->shared_size &&
	       size <= cfg->shared_size - offs;
}

/* Check the layout the remote wrote and take the mailboxes from it */
static bool qmp_read_layout(struct qcom_mbox_qmp_priv *priv)
{
	const struct qcom_mbox_qmp_config *cfg = priv->cfg;
	uint32_t local_offs = 0;
	uint32_t local_size = 0;
	uint32_t remote_offs = 0;
	uint32_t remote_size = 0;

	local_size = io_read32(local_ep(priv) + QMP_EP_MBOX_SIZE);
	local_offs = io_read32(local_ep(priv) + QMP_EP_MBOX_OFFSET);
	remote_size = io_read32(remote_ep(priv) + QMP_EP_MBOX_SIZE);
	remote_offs = io_read32(remote_ep(priv) + QMP_EP_MBOX_OFFSET);

	if (!mbox_fits(cfg, local_offs, local_size) ||
	    !mbox_fits(cfg, remote_offs, remote_size))
		return false;

	/* The two mailboxes must not overlap */
	if (local_offs + local_size > remote_offs &&
	    remote_offs + remote_size > local_offs)
		return false;

	priv->local_mbox = cfg->desc_base + local_offs;
	priv->remote_mbox = cfg->desc_base + remote_offs;
	priv->local_size = local_size - QMP_MBOX_DATA;
	priv->remote_size = remote_size - QMP_MBOX_DATA;

	return true;
}

static void qmp_link_down(struct qcom_mbox_qmp_priv *priv)
{
	if (priv->state != QMP_STATE_LINK_DOWN) {
		io_write32(local_ep(priv) + QMP_EP_CH_STATE, QMP_STATE_DOWN);
		io_write32(local_ep(priv) + QMP_EP_LINK_STATE, QMP_STATE_DOWN);
		qmp_ack_remote(priv);
		qmp_notify(priv);
	}

	priv->state = QMP_STATE_LINK_DOWN;
	priv->local_mbox = 0;
	priv->remote_mbox = 0;
	priv->local_size = 0;
	priv->remote_size = 0;
}

static void handle_link_down(struct qcom_mbox_qmp_priv *priv)
{
	vaddr_t desc = priv->cfg->desc_base;

	/* The remote has not written the descriptor yet */
	if (io_read32(desc + QMP_DESC_MAGIC) != QMP_MAGIC)
		return;

	if (io_read32(desc + QMP_DESC_VERSION) != QMP_VERSION ||
	    io_read32(desc + QMP_DESC_FEATURES) || !qmp_read_layout(priv))
		return;

	io_write32(priv->local_mbox + QMP_MBOX_LEN, 0);
	io_write32(local_ep(priv) + QMP_EP_CH_STATE, QMP_STATE_DOWN);
	io_write32(local_ep(priv) + QMP_EP_LINK_STATE, QMP_STATE_UP);
	qmp_ack_remote(priv);
	priv->state = QMP_STATE_LINK_NEGOTIATION;
	qmp_notify(priv);
}

static void handle_link_negotiation(struct qcom_mbox_qmp_priv *priv)
{
	bool changed = qmp_ack_remote(priv);

	if (io_read32(remote_ep(priv) + QMP_EP_LINK_STATE) == QMP_STATE_UP &&
	    io_read32(local_ep(priv) + QMP_EP_LINK_STATE_ACK) ==
	    QMP_STATE_UP) {
		io_write32(local_ep(priv) + QMP_EP_CH_STATE, QMP_STATE_UP);
		priv->state = QMP_STATE_LOCAL_CONNECTING;
		changed = true;
	}

	if (changed)
		qmp_notify(priv);
}

static void handle_local_connecting(struct qcom_mbox_qmp_priv *priv)
{
	bool changed = qmp_ack_remote(priv);

	if (io_read32(remote_ep(priv) + QMP_EP_LINK_STATE) != QMP_STATE_UP) {
		qmp_link_down(priv);
		return;
	}

	if (io_read32(local_ep(priv) + QMP_EP_CH_STATE_ACK) == QMP_STATE_UP &&
	    io_read32(remote_ep(priv) + QMP_EP_CH_STATE) == QMP_STATE_UP)
		priv->state = QMP_STATE_E2E_CONNECTED;

	if (changed)
		qmp_notify(priv);
}

static void handle_connected(struct qcom_mbox_qmp_priv *priv)
{
	bool changed = qmp_ack_remote(priv);

	if (io_read32(remote_ep(priv) + QMP_EP_LINK_STATE) != QMP_STATE_UP) {
		qmp_link_down(priv);
		return;
	}

	/* The remote closed the channel: wait until it opens it again */
	if (io_read32(remote_ep(priv) + QMP_EP_CH_STATE) != QMP_STATE_UP)
		priv->state = QMP_STATE_LOCAL_CONNECTING;

	if (changed)
		qmp_notify(priv);
}

static void qmp_process(struct qcom_mbox_qmp_priv *priv)
{
	/* The remote reset and took the descriptor away */
	if (priv->state != QMP_STATE_LINK_DOWN &&
	    io_read32(priv->cfg->desc_base + QMP_DESC_MAGIC) != QMP_MAGIC) {
		priv->state = QMP_STATE_LINK_DOWN;
		return;
	}

	switch (priv->state) {
	case QMP_STATE_LINK_DOWN:
		handle_link_down(priv);
		break;
	case QMP_STATE_LINK_NEGOTIATION:
		handle_link_negotiation(priv);
		break;
	case QMP_STATE_LOCAL_CONNECTING:
		handle_local_connecting(priv);
		break;
	case QMP_STATE_E2E_CONNECTED:
		handle_connected(priv);
		break;
	default:
		panic();
	}
}

static TEE_Result qmp_connect(struct qcom_mbox_qmp_priv *priv)
{
	uint64_t timeout = timeout_init_us(QMP_CONNECT_TIMEOUT_US);
	vaddr_t desc = priv->cfg->desc_base;

	do {
		qmp_process(priv);
		if (priv->state == QMP_STATE_E2E_CONNECTED)
			return TEE_SUCCESS;
		udelay(QMP_CONNECT_POLL_US);
	} while (!timeout_elapsed(timeout));

	EMSG("QMP: not connected, state %d", (int)priv->state);
	if (priv->state == QMP_STATE_LINK_DOWN)
		EMSG("QMP: magic %#"PRIx32" version %"PRIu32
		     " features %#"PRIx32,
		     io_read32(desc + QMP_DESC_MAGIC),
		     io_read32(desc + QMP_DESC_VERSION),
		     io_read32(desc + QMP_DESC_FEATURES));

	return TEE_ERROR_TIMEOUT;
}

static void qmp_copy_to_mbox(vaddr_t dst, const uint8_t *src, size_t len)
{
	uint32_t word = 0;
	size_t n = 0;

	for (n = 0; n < len; n += sizeof(word)) {
		word = 0;
		memcpy(&word, src + n, MIN(len - n, sizeof(word)));
		io_write32(dst + n, word);
	}
}

static void qmp_copy_from_mbox(uint8_t *dst, vaddr_t src, size_t len)
{
	uint32_t word = 0;
	size_t n = 0;

	for (n = 0; n < len; n += sizeof(word)) {
		word = io_read32(src + n);
		memcpy(dst + n, &word, MIN(len - n, sizeof(word)));
	}
}

static TEE_Result qmp_request_channel(struct mbox_controller *controller,
				      const uint32_t *args __unused,
				      size_t args_count,
				      struct mbox_chan **chan)
{
	struct qcom_mbox_qmp_priv *priv = mbox_controller_get_priv(controller);
	TEE_Result res = TEE_ERROR_GENERIC;

	if (args_count || !priv || !priv->cfg)
		return TEE_ERROR_BAD_PARAMETERS;

	res = qmp_connect(priv);
	if (res)
		return res;

	*chan = &priv->chan;

	return TEE_SUCCESS;
}

static TEE_Result qmp_send_sync(const struct mbox_chan *chan, void *req)
{
	struct qcom_mbox_qmp_priv *priv = chan_to_priv(chan);
	struct qcom_mbox_msg *msg = req;

	if (!msg || !msg->buf || !msg->len)
		return TEE_ERROR_BAD_PARAMETERS;

	qmp_process(priv);
	if (priv->state != QMP_STATE_E2E_CONNECTED)
		return TEE_ERROR_BAD_STATE;

	if (msg->len > priv->local_size)
		return TEE_ERROR_EXCESS_DATA;

	/* The remote clears the length once it has taken the message */
	if (io_read32(priv->local_mbox + QMP_MBOX_LEN))
		return TEE_ERROR_BUSY;

	qmp_copy_to_mbox(priv->local_mbox + QMP_MBOX_DATA, msg->buf, msg->len);
	/* The remote reads the message as soon as it sees the length */
	dsb();
	io_write32(priv->local_mbox + QMP_MBOX_LEN, msg->len);
	qmp_notify(priv);

	return TEE_SUCCESS;
}

static TEE_Result qmp_recv_sync(const struct mbox_chan *chan, void *req)
{
	struct qcom_mbox_qmp_priv *priv = chan_to_priv(chan);
	struct qcom_mbox_msg *msg = req;
	uint32_t len = 0;

	if (!msg || !msg->buf)
		return TEE_ERROR_BAD_PARAMETERS;

	qmp_process(priv);
	if (priv->state != QMP_STATE_E2E_CONNECTED)
		return TEE_ERROR_BAD_STATE;

	len = io_read32(priv->remote_mbox + QMP_MBOX_LEN);
	if (!len)
		return TEE_ERROR_NO_DATA;
	/* The remote wrote the message before the length */
	dsb();

	if (len > priv->remote_size) {
		EMSG("QMP: message of %"PRIu32" bytes, mailbox of %zu", len,
		     priv->remote_size);
		io_write32(priv->remote_mbox + QMP_MBOX_LEN, 0);
		qmp_notify(priv);
		return TEE_ERROR_COMMUNICATION;
	}

	if (len > msg->len) {
		msg->len = len;
		return TEE_ERROR_SHORT_BUFFER;
	}

	qmp_copy_from_mbox(msg->buf, priv->remote_mbox + QMP_MBOX_DATA, len);
	msg->len = len;
	/* Clearing the length gives the mailbox back to the remote */
	dsb();
	io_write32(priv->remote_mbox + QMP_MBOX_LEN, 0);
	qmp_notify(priv);

	return TEE_SUCCESS;
}

const struct mbox_controller_ops qcom_mbox_qmp_ops = {
	.request_channel = qmp_request_channel,
	.send_sync = qmp_send_sync,
	.recv_sync = qmp_recv_sync,
};
