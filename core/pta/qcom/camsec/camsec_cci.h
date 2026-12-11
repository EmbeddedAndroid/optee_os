/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */
#ifndef __CAMSEC_CCI_H
#define __CAMSEC_CCI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <pta_qcom_camsec.h>
#include <tee_api_types.h>

#define CAMSEC_MAX_CCI		2
#define CAMSEC_CCI_MASTERS	2
#define CAMSEC_CCI_QUEUES	2

/*
 * Sensor registers, inclusive, that may be written while its stream is
 * protected; zero: only with 0 (a test pattern may be turned off only)
 */
struct camsec_cci_range {
	uint16_t first;
	uint16_t last;
	bool zero;
};

/*
 * A sensor as the board wires it: its CSI PHY, the CCI instance and
 * master its I2C bus hangs off, its 7-bit address, and the addresses of
 * the other devices on that bus (writes to any other address, the
 * general call included, are checked as writes to the sensor). Sensors
 * with 16-bit register addresses only, one per master and per PHY.
 * Whether a write may reach the sensor is decided when it is loaded,
 * which assumes the slave address a queue sets applies to that queue's
 * commands only.
 */
struct camsec_cci_sensor {
	uint8_t phy;
	uint8_t cci;
	uint8_t master;
	uint8_t sid;
	const struct camsec_cci_range *allow;
	size_t nallow;
	const uint8_t *other;
	size_t nother;
};

/* Where the command stream loaded into one queue stands */
struct camsec_cci_queue {
	bool sid_known;
	uint8_t sid;
	uint8_t pend;		/* words of the current command still to come */
	uint8_t rem;		/* data bytes in those words */
	bool check;		/* the command writes a protected sensor */
	bool cont;		/* the I2C write goes on in the next command */
	uint16_t next;		/* register of the next data byte */
	/* Where commands start is not known until a master reset */
	bool lost;
};

struct camsec_cci_inst {
	struct camsec_cci_queue q[CAMSEC_CCI_MASTERS][CAMSEC_CCI_QUEUES];
	/* IRQ_STATUS_0 bits that end a master's reset or halt, 0: none */
	uint32_t settle[CAMSEC_CCI_MASTERS];
	/* When it may end (hw->timeout), armed after a reset or halt write */
	uint64_t hold[CAMSEC_CCI_MASTERS];
	/* The settle bits seen so far */
	uint32_t seen[CAMSEC_CCI_MASTERS];
};

struct camsec_cci_state {
	struct camsec_cci_inst cci[CAMSEC_MAX_CCI];
};

struct camsec_cci_hw {
	unsigned int ncci;
	uint64_t base[CAMSEC_MAX_CCI];
	uint32_t (*rd)(void *ctx, uint64_t pa);
	void (*wr)(void *ctx, uint64_t pa, uint32_t val);
	/* Whether CCI instance cci answers register accesses now */
	bool (*powered)(void *ctx, unsigned int cci);
	void *ctx;
	const struct camsec_cci_sensor *sensor;
	size_t nsensor;
	uint32_t depth[CAMSEC_CCI_QUEUES];	/* words per queue */
	uint64_t (*timeout)(void *ctx, uint32_t us);
	bool (*expired)(void *ctx, uint64_t t);
};

bool camsec_cci_reg_ok(uint32_t off, bool write);
/* phys: the CSI PHYs (bit per PHY) carrying a protected stream now */
TEE_Result camsec_cci_io(const struct camsec_cci_hw *hw,
			 struct camsec_cci_state *st, uint32_t phys,
			 uint64_t base, struct pta_qcom_camsec_cci_op *op,
			 size_t nop);
/* Whether a stream on PHY phy gets its sensor's CCI writes filtered */
bool camsec_cci_filtered(const struct camsec_cci_hw *hw, unsigned int phy);
/*
 * Before PHY phy is protected: its sensor must be known, its CCI clocked,
 * and its master's queues empty and in step with the filter.
 */
TEE_Result camsec_cci_protect(const struct camsec_cci_hw *hw,
			      struct camsec_cci_state *st, unsigned int phy);

#endif /* __CAMSEC_CCI_H */
