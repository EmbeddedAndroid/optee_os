/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef QCOM_MBOX_QMP_H
#define QCOM_MBOX_QMP_H

#include <drivers/mailbox_controller.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <types_ext.h>

/*
 * struct qcom_mbox_qmp_config - Static configuration of a QMP link
 * @desc_base:    descriptor at the start of the area shared with the remote
 * @shared_size:  size in bytes of that area, the two mailboxes included
 * @signal_reg:   doorbell register that tells the remote something changed,
 *                0 if there is none
 * @signal_value: value written to @signal_reg
 */
struct qcom_mbox_qmp_config {
	vaddr_t desc_base;
	size_t shared_size;
	vaddr_t signal_reg;
	uint32_t signal_value;
};

/* Connection steps, in the order a channel goes through them */
enum qcom_mbox_qmp_state {
	QMP_STATE_LINK_DOWN = 0,
	QMP_STATE_LINK_NEGOTIATION,
	QMP_STATE_LOCAL_CONNECTING,
	QMP_STATE_E2E_CONNECTED,
};

/*
 * struct qcom_mbox_qmp_priv - Run-time state of a QMP link
 * @chan:        the one channel of the link, given to the consumer
 * @cfg:         configuration, set by the SoC code before the controller is
 *               registered
 * @state:       connection state
 * @local_mbox:  mailbox we transmit to
 * @remote_mbox: mailbox we receive from
 * @local_size:  largest message we can send
 * @remote_size: largest message we can receive
 *
 * The mailbox fields are valid from QMP_STATE_LINK_NEGOTIATION on. The SoC
 * code allocates one per link and gives it to the controller descriptor as
 * priv.
 */
struct qcom_mbox_qmp_priv {
	struct mbox_chan chan;
	const struct qcom_mbox_qmp_config *cfg;
	enum qcom_mbox_qmp_state state;
	vaddr_t local_mbox;
	vaddr_t remote_mbox;
	size_t local_size;
	size_t remote_size;
};

extern const struct mbox_controller_ops qcom_mbox_qmp_ops;

#endif /* QCOM_MBOX_QMP_H */
