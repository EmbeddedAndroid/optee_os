/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

/*
 * Device permissions: let a device reach a buffer of lent protected
 * memory, per buffer, at the normal world kernel's request. The device is
 * named by the path of its node in the device tree; the secure world
 * decides from its own description and policy what the device may get,
 * and maps the buffer for it. Only the REE kernel may open a session.
 */

#ifndef __PTA_DEVICE_PERMISSIONS_H
#define __PTA_DEVICE_PERMISSIONS_H

#define PTA_DEVICE_PERMISSIONS_UUID { 0xfebaa2b9, 0xe0a2, 0x42aa, \
		{ 0xbf, 0x77, 0xef, 0xb2, 0x2e, 0x91, 0x90, 0xfe } }

/* Permissions */
#define PTA_DEVPERM_READ		BIT32(0)
#define PTA_DEVPERM_WRITE		BIT32(1)

/*
 * Resolve a device
 *
 * [in]      memref[0]   Path of the device's DT node, NUL terminated
 * [out]     value[1].a  Device handle
 * [out]     value[1].b  Widest permissions the device may get
 *
 * TEE_ERROR_ITEM_NOT_FOUND - no such protected device
 */
#define PTA_DEVPERM_CMD_GET_DEVICE	0x0

/*
 * Map a buffer for a device
 *
 * [in]      value[0].a  Device handle
 * [in]      value[0].b  Permissions
 * [in]      value[1].a  First physical page number, low 32 bits
 * [in]      value[1].b  First physical page number, high 32 bits
 * [in]      value[2].a  Number of pages
 * [out]     value[3].a  First page number of the device address
 * [out]     value[3].b  Grant ID
 *
 * In some use cases a device may only read: it then gets the buffer
 * read-only whatever it asks for. The returned grant does not say which
 * permissions were given.
 *
 * TEE_ERROR_ACCESS_DENIED - not lent protected memory, a use case the
 *	device may not get, permissions wider than the device's, or write
 *	only in a use case where it may only read
 * TEE_ERROR_OUT_OF_MEMORY - no room in the device's address window or
 *	tables, or too many grants
 * TEE_ERROR_BAD_STATE - the device's translation is not as set up
 */
#define PTA_DEVPERM_CMD_GRANT		0x1

/*
 * Unmap a buffer; the device no longer reaches it when this returns
 *
 * [in]      value[0].a  Device handle
 * [in]      value[0].b  Grant ID
 *
 * TEE_ERROR_ITEM_NOT_FOUND - no such grant
 */
#define PTA_DEVPERM_CMD_REVOKE		0x2

/*
 * State of a device
 *
 * [in]      value[0].a  Device handle
 * [out]     value[1].a  Live grants
 * [out]     value[1].b  Faults since the last call
 * [out]     value[2].a  Syndrome of the last fault
 * [out]     value[2].b  Device address of the last fault, low 32 bits
 */
#define PTA_DEVPERM_CMD_INFO		0x3

/* Revoke every grant (a new kernel after kexec) */
#define PTA_DEVPERM_CMD_RESET		0x4

#endif /* __PTA_DEVICE_PERMISSIONS_H */
