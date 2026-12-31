/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_api_loopdet.c — ME 65528 ONU loop detection's calls (omcid_loopdet.h, omcid_me_loopdet.c). */
#include "plat/falcon/falcon.h"
#include "omcid_loopdet.h"
#include "omcid_lct.h"
#include "omcid_qos.h"
#include "base/base.h"
#include <string.h>

int plat_loop_init(struct plat *p)
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.id = OMCID_GPE_TBL_EXC_ETHERTYPE;
	e.index = 1;
	((u8 *)e.data)[0] = (u8)(OMCID_LOOPDET_ETHERTYPE >> 8);   /* entry byte 16, big-endian */
	((u8 *)e.data)[1] = (u8)OMCID_LOOPDET_ETHERTYPE;
	return falcon_said(omci_api_table_write(p ? p->ctx : NULL, 2, &e));
}

int plat_loop_watch(struct plat *p, u32 uni, bool on, bool cut)
{
	struct omci_ctx *ctx = p ? p->ctx : NULL;
	u32 c[3] = { uni, on, cut };
	int rc = omci_api_lan_exception_setup(ctx, (u8)uni, 0, 0x200000u, 0, 0, 0);
	return falcon_said(rc != 0 ? rc : omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_DETECTION_CFG_SET, c, (u32)sizeof c));
}

int plat_loop_send(struct plat *p, u32 uni, u16 svlan, u16 cvlan)
{
	struct { u32 lan; u16 svlan, cvlan; } f = { uni, svlan, cvlan };
	return falcon_said(omci_api_issue(p ? p->ctx : NULL, OMCID_IOC_LAN_LOOP_DETECTION_PKT_SEND, &f, 8u));
}

int plat_loop_cut(struct plat *p, u32 uni)
{
	u32 w = uni;
	return falcon_said(omci_api_issue(p ? p->ctx : NULL, OMCID_IOC_LAN_PORT_DISABLE, &w, 4u));
}
