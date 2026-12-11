// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * CCI register access for the camera driver while the CCI is kept from
 * the normal world: only the registers the driver programs, only while
 * the CCI is clocked, and, while a sensor's stream is protected, only the
 * I2C writes to it that its sensor table allows.
 */

#include <pta_qcom_camsec.h>
#include <string.h>
#include <tee_api_defines.h>
#include <util.h>

#include "camsec_cci.h"

/*
 * Reads: top (version, reset, queue start, CID sync timers, halt), the
 * two masters' bus and read registers, their two queues each, and the
 * interrupt block. Writes: the registers the driver writes among them.
 */
bool camsec_cci_reg_ok(uint32_t off, bool write)
{
	uint32_t q = off & 0xff;

	if (off & 3)
		return false;
	if (write) {
		if (off == 0x4 || off == 0x8 || off == 0x34 ||
		    (off >= 0x10 && off <= 0x30))
			return true;
		if ((off >= 0x100 && off <= 0x110) ||
		    (off >= 0x200 && off <= 0x210) ||
		    off == 0x120 || off == 0x220)
			return true;
		if (off >= 0x300 && off < 0x700)
			return q == 0x0 || q == 0x10;
		return off == 0xc00 || off == 0xc04 || off == 0xc08 ||
		       off == 0xc10 || off == 0xc14;
	}
	if (off <= 0x34)
		return true;
	if ((off >= 0x100 && off <= 0x120) || (off >= 0x200 && off <= 0x220))
		return true;
	if (off >= 0x300 && off < 0x700 && q <= 0x18)
		return true;
	return off >= 0xc00 && off <= 0xc18;
}

/* The CCI command stream (KMD cam_cci_dev.h, cam_cci_hwreg.h) */
#define CCI_RESET_CMD		0x4
#define CCI_QUEUE_START		0x8
#define CCI_HALT_REQ		0x34
#define CCI_IRQ_GLOBAL_CLEAR	0xc00
#define CCI_IRQ_CLEAR_0		0xc08
#define CCI_IRQ_STATUS_0	0xc0c
#define CCI_RST_DONE_ACK	BIT32(24)
#define CCI_M0_HALT_ACK		BIT32(25)
#define CCI_RESET_ALL		0x1
/* Longer than a CCI reset or halt takes */
#define CCI_RESET_HOLD_US	100
#define CCI_M0_RESET		0x3f0
#define CCI_M1_RESET		0x3f000
/* Every RESET_CMD bit the driver writes (CCI_RESET_CMD_RMSK) */
#define CCI_RESET_KNOWN		0x0f73f3f7U
#define CCI_Q_BASE		0x300
#define CCI_Q_EXEC_WORD_CNT	0x0
#define CCI_Q_CUR_WORD_CNT	0x4
#define CCI_Q_LOAD_DATA		0x10
#define CCI_CMD_SET_PARAM	1
#define CCI_CMD_WAIT		2
#define CCI_CMD_WAIT_SYNC	3
#define CCI_CMD_LOCK		6
#define CCI_CMD_UNLOCK		7
#define CCI_CMD_REPORT		8
#define CCI_CMD_WRITE		9
#define CCI_CMD_READ		10
#define CCI_CMD_WRITE_DISABLE_P	11
#define CCI_CMD_READ_DISABLE_P	12
/* Length nibble of a write the next write continues (0xe: and an IRQ) */
#define CCI_WRITE_GOES_ON	0xe
#define CCI_WRITE_MAX		11

static unsigned int q_off(unsigned int m, unsigned int q)
{
	return CCI_Q_BASE + m * 0x200 + q * 0x100;
}

static uint32_t master_reset(unsigned int m)
{
	return m ? CCI_M1_RESET : CCI_M0_RESET;
}

static uint32_t cur_words(const struct camsec_cci_hw *hw, unsigned int cci,
			  unsigned int m, unsigned int i)
{
	return hw->rd(hw->ctx, hw->base[cci] + q_off(m, i) +
		      CCI_Q_CUR_WORD_CNT);
}

/* The table's sensor for a PHY, if it can be protected */
static const struct camsec_cci_sensor *
phy_sensor(const struct camsec_cci_hw *hw, unsigned int phy)
{
	const struct camsec_cci_sensor *s = NULL;
	size_t k = 0;

	for (k = 0; k < hw->nsensor && !s; k++)
		if (hw->sensor[k].phy == phy)
			s = hw->sensor + k;
	if (!s || s->phy >= 32 || s->cci >= hw->ncci ||
	    s->master >= CAMSEC_CCI_MASTERS)
		return NULL;
	/* One sensor per master: the first in the table */
	for (k = 0; hw->sensor + k != s; k++)
		if (hw->sensor[k].cci == s->cci &&
		    hw->sensor[k].master == s->master)
			return NULL;
	return s;
}

static const struct camsec_cci_sensor *
protected_sensor(const struct camsec_cci_hw *hw, unsigned int cci,
		 unsigned int m, uint32_t phys)
{
	const struct camsec_cci_sensor *s = NULL;
	size_t k = 0;

	for (k = 0; k < hw->nsensor; k++) {
		s = hw->sensor + k;
		if (s->cci == cci && s->master == m && s->phy < 32 &&
		    phys & BIT32(s->phy) && phy_sensor(hw, s->phy) == s)
			return s;
	}
	return NULL;
}

static const struct camsec_cci_range *
range_of(const struct camsec_cci_sensor *s, uint32_t r)
{
	size_t i = 0;

	for (i = 0; i < s->nallow; i++)
		if (r >= s->allow[i].first && r <= s->allow[i].last)
			return s->allow + i;
	return NULL;
}

static bool regs_allowed(const struct camsec_cci_sensor *s, uint32_t first,
			 uint32_t n)
{
	uint32_t r = 0;

	for (r = first; r < first + n; r++)
		if (!range_of(s, r))
			return false;
	return true;
}

/* Whether a write on queue q may reach sensor s */
static bool may_reach(const struct camsec_cci_queue *q,
		      const struct camsec_cci_sensor *s)
{
	size_t k = 0;

	if (!q->sid_known)
		return true;
	for (k = 0; k < s->nother; k++)
		if (q->sid == s->other[k])
			return false;
	return true;
}

static bool q_idle(const struct camsec_cci_queue *q)
{
	return !q->pend && !q->cont && !q->lost;
}

/*
 * Something the filter cannot follow: refused while a sensor on the
 * master is protected, otherwise the queue is lost until a reset.
 */
static bool desync(struct camsec_cci_queue *q,
		   const struct camsec_cci_sensor *s)
{
	if (s)
		return false;
	q->lost = true;
	return true;
}

/* The data bytes of w from byte index i on, while the command has some */
static bool data_bytes(struct camsec_cci_queue *q,
		       const struct camsec_cci_sensor *s, uint32_t w,
		       unsigned int i)
{
	const struct camsec_cci_range *r = NULL;
	uint8_t b = 0;

	for (; i < 4 && q->rem; i++, q->rem--, q->next++) {
		b = w >> (8 * i);
		if (!q->check)
			continue;
		r = range_of(s, q->next);
		if (!r || (r->zero && b))
			return false;
	}
	return true;
}

/*
 * One word loaded into queue q; sib: the master's other queue (the slave
 * address may be the master's, not the queue's). s: the protected sensor
 * on this master, if any. Follows the stream as the CCI will execute it:
 * a command starts a word and takes 1 + its byte count bytes, so the
 * first word of a write holds its length and, unless it continues an
 * earlier one, the 16-bit register it starts at; registers are checked
 * there, values byte by byte. A continued write is followed within its
 * queue only. *data_word: the word was refused as data of an accepted
 * command.
 */
static bool load_word(struct camsec_cci_queue *q,
		      const struct camsec_cci_queue *sib,
		      const struct camsec_cci_sensor *s, uint32_t w,
		      bool *data_word)
{
	unsigned int opc = w & 0xf;
	unsigned int n = (w >> 4) & 0xf;
	bool write = opc == CCI_CMD_WRITE || opc == CCI_CMD_WRITE_DISABLE_P;
	bool check = false;
	unsigned int len = 0;
	unsigned int first = 0;
	uint32_t reg = 0;
	uint32_t data = 0;

	*data_word = false;
	if (q->lost)
		return !s;
	if (q->pend) {
		*data_word = true;
		if (!data_bytes(q, s, w, 0))
			return false;
		q->pend--;
		return true;
	}
	/* Whether the CCI ends a continued write here is not known */
	if (q->cont && !write)
		return desync(q, s);
	switch (opc) {
	case CCI_CMD_SET_PARAM:
		q->sid = (w >> 4) & 0x7f;
		q->sid_known = true;
		return true;
	case CCI_CMD_WAIT:
	case CCI_CMD_WAIT_SYNC:
	case CCI_CMD_LOCK:
	case CCI_CMD_UNLOCK:
	case CCI_CMD_REPORT:
	case CCI_CMD_READ:
	case CCI_CMD_READ_DISABLE_P:
		return true;
	case CCI_CMD_WRITE:
	case CCI_CMD_WRITE_DISABLE_P:
		break;
	default:
		return desync(q, s);
	}

	len = n >= CCI_WRITE_GOES_ON ? CCI_WRITE_MAX : n;
	if (!len || len > CCI_WRITE_MAX)
		return desync(q, s);
	check = s && (may_reach(q, s) || may_reach(sib, s));
	if (q->cont) {
		reg = q->next;
		data = len;
		first = 1;
	} else if (len >= 2) {
		reg = ((w >> 8) & 0xff) << 8 | ((w >> 16) & 0xff);
		data = len - 2;
		first = 3;
	} else {
		/* Half a register address: nothing a filter can follow */
		if (check)
			return false;
		first = 4;
	}
	if (check && data && !regs_allowed(s, reg, data))
		return false;
	q->check = check;
	q->next = reg;
	q->rem = data;
	if (!data_bytes(q, s, w, first))
		return false;
	q->cont = n >= CCI_WRITE_GOES_ON;
	q->pend = (len + 1 + 3) / 4 - 1;
	return true;
}

/*
 * Whether master m's last reset or halt is over: every ack it waits for
 * seen (the driver clears them once read) and the hold, if any, expired.
 */
static bool ack_ends(const struct camsec_cci_hw *hw,
		     struct camsec_cci_inst *in, unsigned int m,
		     uint32_t status)
{
	in->seen[m] |= in->settle[m] & status;
	if (in->seen[m] != in->settle[m] ||
	    (in->hold[m] && !hw->expired(hw->ctx, in->hold[m])))
		return false;
	in->settle[m] = 0;
	in->hold[m] = 0;
	in->seen[m] = 0;
	return true;
}

/*
 * A reset or halt of master m. The driver's master reset (its RESET_CMD
 * field and bit 0) empties its queues; any other reset bits, or a halt,
 * may drop words: an empty queue between commands stays in step (its
 * slave address is forgotten), any other is lost. loaded: the words
 * loaded into each queue earlier in the batch. Either way the master
 * takes no words until IRQ_STATUS_0 shows the matching ack: RST_DONE for
 * a reset, the master's own halt ack for a halt (the driver follows a
 * halt with a reset). An ack seen within CCI_RESET_HOLD_US of the write
 * may be stale (latched before it, or raised by another reset: there is
 * one RST_DONE for the CCI), so the hold, armed once the write is done,
 * must run out too.
 */
static void reset_master(const struct camsec_cci_hw *hw, unsigned int cci,
			 struct camsec_cci_inst *in, unsigned int m,
			 uint32_t off, uint32_t v, uint32_t *loaded)
{
	uint32_t full = master_reset(m);
	uint32_t ack = CCI_RST_DONE_ACK;
	struct camsec_cci_queue *q = in->q[m];
	unsigned int i = 0;

	if (off == CCI_HALT_REQ)
		ack = CCI_M0_HALT_ACK << m;
	for (i = 0; i < CAMSEC_CCI_QUEUES; i++) {
		if (off == CCI_RESET_CMD && (v & full) == full)
			q[i] = (struct camsec_cci_queue){ };
		else if (q_idle(q + i) && !loaded[i] &&
			 !cur_words(hw, cci, m, i))
			q[i].sid_known = false;
		else
			q[i].lost = true;
		loaded[i] = 0;
	}
	in->settle[m] |= ack;
	in->seen[m] &= ~ack;
}

/*
 * After a reset or halt is written: every master still waiting holds,
 * since this write may raise the ack it waits for.
 */
static void arm_holds(const struct camsec_cci_hw *hw,
		      struct camsec_cci_inst *in)
{
	unsigned int m = 0;

	for (m = 0; m < CAMSEC_CCI_MASTERS; m++)
		if (in->settle[m])
			in->hold[m] = hw->timeout(hw->ctx, CCI_RESET_HOLD_US);
}

/* Acks in an IRQ_STATUS_0 value read after every reset of the batch */
static void see_acks(const struct camsec_cci_hw *hw,
		     struct camsec_cci_inst *in, uint32_t status)
{
	unsigned int m = 0;

	for (m = 0; m < CAMSEC_CCI_MASTERS; m++)
		if (in->settle[m])
			ack_ends(hw, in, m, status);
}

static bool settled(const struct camsec_cci_hw *hw, unsigned int cci,
		    struct camsec_cci_inst *in, unsigned int m)
{
	if (!in->settle[m] ||
	    ack_ends(hw, in, m, hw->rd(hw->ctx, hw->base[cci] +
				       CCI_IRQ_STATUS_0)))
		return true;
	if (in->seen[m] != in->settle[m])
		return false;
	while (!hw->expired(hw->ctx, in->hold[m]))
		;
	return ack_ends(hw, in, m, 0);
}

/*
 * The stream filter runs on a copy of the CCI's state so that a refused
 * batch leaves both the CCI and the state as they were. *pm, *pi: the
 * queue a refused data word was for.
 */
static bool filter(const struct camsec_cci_hw *hw, unsigned int cci,
		   uint32_t phys, struct camsec_cci_inst *in,
		   const struct pta_qcom_camsec_cci_op *op, size_t nop,
		   unsigned int *pm, unsigned int *pi)
{
	const struct camsec_cci_sensor *s[CAMSEC_CCI_MASTERS] = { };
	uint32_t room[CAMSEC_CCI_MASTERS][CAMSEC_CCI_QUEUES] = { };
	bool known[CAMSEC_CCI_MASTERS][CAMSEC_CCI_QUEUES] = { };
	uint32_t loaded[CAMSEC_CCI_MASTERS][CAMSEC_CCI_QUEUES] = { };
	bool reset = false;
	struct camsec_cci_queue *q = NULL;
	bool data_word = false;
	unsigned int m = 0;
	unsigned int i = 0;
	uint32_t cnt = 0;
	uint32_t off = 0;
	uint32_t v = 0;
	size_t k = 0;

	*pm = CAMSEC_CCI_MASTERS;
	for (m = 0; m < CAMSEC_CCI_MASTERS; m++)
		s[m] = protected_sensor(hw, cci, m, phys);
	for (k = 0; k < nop; k++) {
		if (op[k].op != PTA_QCOM_CAMSEC_CCI_WRITE)
			continue;
		off = op[k].off;
		v = op[k].val;
		if (off == CCI_RESET_CMD || off == CCI_HALT_REQ) {
			/*
			 * Bits the driver never writes; every reset it writes
			 * has bit 0 (resets without it are not modelled) and
			 * every halt names a master
			 */
			if (v & (off == CCI_RESET_CMD ? ~CCI_RESET_KNOWN :
				 ~(BIT32(CAMSEC_CCI_MASTERS) - 1)) ||
			    !(v & (off == CCI_RESET_CMD ? CCI_RESET_ALL :
				   BIT32(CAMSEC_CCI_MASTERS) - 1)))
				return false;
			for (m = 0; m < CAMSEC_CCI_MASTERS; m++)
				if (off == CCI_HALT_REQ ? v & BIT32(m) :
				    v & (master_reset(m) | CCI_RESET_ALL))
					reset_master(hw, cci, in, m, off, v,
						     loaded[m]);
			reset = true;
			continue;
		}
		for (m = 0; m < CAMSEC_CCI_MASTERS; m++) {
			for (i = 0; i < CAMSEC_CCI_QUEUES; i++) {
				q = &in->q[m][i];
				if (off == CCI_QUEUE_START &&
				    v & BIT32(m * 2 + i) && s[m] && q->lost)
					return false;
				/*
				 * Execution may only stop between commands,
				 * after every loaded word
				 */
				if (off == q_off(m, i) + CCI_Q_EXEC_WORD_CNT) {
					cnt = cur_words(hw, cci, m, i) +
					      loaded[m][i];
					if ((q->pend || q->lost || v < cnt) &&
					    !desync(q, s[m]))
						return false;
					continue;
				}
				if (off != q_off(m, i) + CCI_Q_LOAD_DATA)
					continue;
				/*
				 * Words may be lost while it resets (an ack
				 * read now predates any reset in this batch,
				 * and so does its hold) ...
				 */
				if (reset || !settled(hw, cci, in, m)) {
					if (!desync(q, s[m]))
						return false;
					continue;
				}
				/* ... or when loaded into a full queue */
				if (!known[m][i]) {
					cnt = cur_words(hw, cci, m, i);
					if (cnt < hw->depth[i])
						room[m][i] = hw->depth[i] - cnt;
					known[m][i] = true;
				}
				if (!room[m][i]) {
					if (!desync(q, s[m]))
						return false;
					continue;
				}
				room[m][i]--;
				loaded[m][i]++;
				if (load_word(q, &in->q[m][!i], s[m], v,
					      &data_word))
					continue;
				if (data_word) {
					*pm = m;
					*pi = i;
				}
				return false;
			}
		}
	}
	return true;
}

TEE_Result camsec_cci_io(const struct camsec_cci_hw *hw,
			 struct camsec_cci_state *st, uint32_t phys,
			 uint64_t base, struct pta_qcom_camsec_cci_op *op,
			 size_t nop)
{
	struct camsec_cci_inst in = { };
	unsigned int cci = 0;
	unsigned int m = 0;
	unsigned int k = 0;
	size_t last = 0;
	size_t i = 0;

	while (cci < hw->ncci && hw->base[cci] != base)
		cci++;
	if (cci == hw->ncci)
		return TEE_ERROR_ITEM_NOT_FOUND;
	if (!nop || nop > PTA_QCOM_CAMSEC_CCI_MAX_OPS)
		return TEE_ERROR_BAD_PARAMETERS;
	/* All or nothing: a refused access leaves the CCI untouched */
	for (i = 0; i < nop; i++) {
		if (op[i].pad ||
		    (op[i].op != PTA_QCOM_CAMSEC_CCI_READ &&
		     op[i].op != PTA_QCOM_CAMSEC_CCI_WRITE) ||
		    !camsec_cci_reg_ok(op[i].off,
				       op[i].op == PTA_QCOM_CAMSEC_CCI_WRITE))
			return TEE_ERROR_BAD_PARAMETERS;
	}
	if (!hw->powered(hw->ctx, cci))
		return TEE_ERROR_BAD_STATE;
	in = st->cci[cci];
	if (!filter(hw, cci, phys, &in, op, nop, &m, &k)) {
		/* Its command is partly in the queue: the queue never runs */
		if (m < CAMSEC_CCI_MASTERS && st->cci[cci].q[m][k].pend)
			st->cci[cci].q[m][k].lost = true;
		return TEE_ERROR_ACCESS_DENIED;
	}
	/* The filter set up the batch's resets: their acks follow them */
	for (i = 0; i < nop; i++)
		if (op[i].op == PTA_QCOM_CAMSEC_CCI_WRITE &&
		    (op[i].off == CCI_RESET_CMD || op[i].off == CCI_HALT_REQ))
			last = i + 1;
	for (i = 0; i < nop; i++) {
		if (op[i].op == PTA_QCOM_CAMSEC_CCI_WRITE) {
			/*
			 * The driver clears the acks it read, which may by now
			 * also stand for a reset written after its read: take
			 * them from the status before the clear does
			 */
			if (i >= last && (op[i].off == CCI_IRQ_CLEAR_0 ||
					  op[i].off == CCI_IRQ_GLOBAL_CLEAR))
				see_acks(hw, &in, hw->rd(hw->ctx, base +
							 CCI_IRQ_STATUS_0));
			hw->wr(hw->ctx, base + op[i].off, op[i].val);
			if (op[i].off == CCI_RESET_CMD ||
			    op[i].off == CCI_HALT_REQ)
				arm_holds(hw, &in);
			continue;
		}
		op[i].val = hw->rd(hw->ctx, base + op[i].off);
		if (op[i].off == CCI_IRQ_STATUS_0 && i >= last)
			see_acks(hw, &in, op[i].val);
	}
	st->cci[cci] = in;
	return TEE_SUCCESS;
}

bool camsec_cci_filtered(const struct camsec_cci_hw *hw, unsigned int phy)
{
	return phy_sensor(hw, phy);
}

TEE_Result camsec_cci_protect(const struct camsec_cci_hw *hw,
			      struct camsec_cci_state *st, unsigned int phy)
{
	const struct camsec_cci_sensor *s = phy_sensor(hw, phy);
	struct camsec_cci_inst *in = NULL;
	struct camsec_cci_queue *q = NULL;
	unsigned int i = 0;

	if (!s)
		return TEE_ERROR_ITEM_NOT_FOUND;
	/* Words held by an unclocked CCI would run once it is clocked again */
	if (!hw->powered(hw->ctx, s->cci))
		return TEE_ERROR_BAD_STATE;
	/*
	 * The filter must know where the next command starts: no reset or
	 * halt pending, empty queues, no command part loaded and not lost
	 * since the last master reset.
	 */
	in = &st->cci[s->cci];
	q = in->q[s->master];
	if (!settled(hw, s->cci, in, s->master))
		return TEE_ERROR_BUSY;
	for (i = 0; i < CAMSEC_CCI_QUEUES; i++)
		if (!q_idle(q + i) || cur_words(hw, s->cci, s->master, i))
			return TEE_ERROR_BUSY;
	/* An address set while nothing was filtered is not trusted */
	for (i = 0; i < CAMSEC_CCI_QUEUES; i++)
		q[i].sid_known = false;
	return TEE_SUCCESS;
}
