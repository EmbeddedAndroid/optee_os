// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * Transport of the messages between tme_intf and the TME over a mailbox that
 * OP-TEE owns. It is used where no firmware at a higher exception level
 * forwards the messages.
 *
 * The header of a message is filled and checked here: the version of the
 * protocol, a CRC of the bytes that follow the header and a transaction ID
 * that the TME echoes in its response.
 */

#include <drivers/mailbox.h>
#include <drivers/qcom/mbox/qcom_mbox.h>
#include <inttypes.h>
#include <kernel/delay.h>
#include <kernel/mutex.h>
#include <stddef.h>
#include <stdint.h>
#include <tee_api_types.h>
#include <trace.h>
#include <util.h>

#include "tme_transport.h"

#define TMECOM_VERSION		0x0100U
#define TMECOM_FIRST_TXN_ID	1U
#define TMECOM_POLL_DELAY_US	200U

static struct mutex tme_mutex = MUTEX_INITIALIZER;
static struct mbox_chan *tme_chan;
static uint32_t tme_txn_id = TMECOM_FIRST_TXN_ID;

/* CRC-16/X-25 */
static uint16_t tme_crc16(const uint8_t *buf, size_t len)
{
	uint16_t crc = 0xffff;
	size_t n = 0;
	int bit = 0;

	for (n = 0; n < len; n++) {
		crc ^= buf[n];
		for (bit = 0; bit < 8; bit++) {
			if (crc & 1)
				crc = (crc >> 1) ^ 0x8408;
			else
				crc >>= 1;
		}
	}

	return ~crc;
}

static TEE_Result tme_get_chan(void)
{
	struct mbox_controller *controller = NULL;

	if (tme_chan)
		return TEE_SUCCESS;

	controller = qcom_mbox_get_controller();
	if (!controller)
		return TEE_ERROR_BAD_STATE;

	return mbox_request_channel(controller, NULL, 0, &tme_chan);
}

static TEE_Result tme_send(void *req, size_t req_size, uint64_t deadline)
{
	struct qcom_mbox_msg msg = { .buf = req, .len = req_size };
	TEE_Result res = TEE_ERROR_GENERIC;

	do {
		res = mbox_send_sync(tme_chan, &msg);
		if (res != TEE_ERROR_BUSY && res != TEE_ERROR_BAD_STATE)
			return res;
		udelay(TMECOM_POLL_DELAY_US);
	} while (!timeout_elapsed(deadline));

	return res == TEE_ERROR_BUSY ? TEE_ERROR_TIMEOUT : res;
}

static TEE_Result tme_recv(uint32_t txn_id, void *resp, size_t *resp_size,
			   uint64_t deadline)
{
	struct tme_msg_hdr *hdr = resp;
	size_t capacity = *resp_size;
	TEE_Result res = TEE_ERROR_GENERIC;

	do {
		struct qcom_mbox_msg msg = { .buf = resp, .len = capacity };

		res = mbox_recv_sync(tme_chan, &msg);
		if (res == TEE_ERROR_NO_DATA) {
			udelay(TMECOM_POLL_DELAY_US);
			continue;
		}
		if (res)
			return res;

		if (msg.len < sizeof(*hdr) || !hdr->version ||
		    hdr->crc != tme_crc16((uint8_t *)resp + sizeof(*hdr),
					  msg.len - sizeof(*hdr))) {
			EMSG("TME: bad response header");
			return TEE_ERROR_COMMUNICATION;
		}

		/* The response to a request that timed out earlier */
		if (hdr->txn_id != txn_id)
			continue;

		*resp_size = msg.len;

		return TEE_SUCCESS;
	} while (!timeout_elapsed(deadline));

	return TEE_ERROR_TIMEOUT;
}

TEE_Result tme_send_recv_message(void *req, size_t req_size, void *resp,
				 size_t *resp_size, uint32_t timeout_ms)
{
	struct tme_msg_hdr *hdr = req;
	TEE_Result res = TEE_ERROR_GENERIC;
	uint32_t timeout_us = 0;
	uint64_t deadline = 0;

	if (!req || !resp || !resp_size || req_size <= sizeof(*hdr) ||
	    *resp_size < sizeof(*hdr) ||
	    MUL_OVERFLOW(timeout_ms, 1000, &timeout_us))
		return TEE_ERROR_BAD_PARAMETERS;

	mutex_lock(&tme_mutex);

	res = tme_get_chan();
	if (res)
		goto out;

	hdr->version = TMECOM_VERSION;
	hdr->txn_id = tme_txn_id;
	hdr->crc = tme_crc16((uint8_t *)req + sizeof(*hdr),
			     req_size - sizeof(*hdr));

	tme_txn_id++;
	if (!tme_txn_id)
		tme_txn_id = TMECOM_FIRST_TXN_ID;

	/* One deadline for sending the request and for the response */
	deadline = timeout_init_us(timeout_us);

	res = tme_send(req, req_size, deadline);
	if (!res)
		res = tme_recv(hdr->txn_id, resp, resp_size, deadline);
out:
	mutex_unlock(&tme_mutex);

	return res;
}
