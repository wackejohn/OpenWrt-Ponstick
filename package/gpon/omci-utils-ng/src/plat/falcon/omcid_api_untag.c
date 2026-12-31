/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_api_untag.c — the frames the packet engine takes to the CPU: the header each has, and which are taken (omcid_plat.h
 * plat_frame_want). The router's discovery frames are copied by bits of an exception profile (omci_api_lan_exception_setup, the profile
 * alone: no port is re-bound). The socket: omcid_sys_exc.c. */
#include "plat/falcon/falcon.h"
#include "omcid_lct.h"
#include "omcid_mcc.h"
#include "base/base.h"
#include <string.h>

/* true = each of the three rows copies (snooping 1) to a queue the "exc" netdev reads, the router's LAN port's profile is read (into
 * *lan_prof) and every GEM port of omcid's is on the GEM profile; false = anything else, a refused read included — then no bit may go on */
static bool omci_api_router_watch_ready(struct omci_ctx *ctx, u8 *lan_prof)
{
	static const u8 rows[3] = { OMCID_UT_EXC_PPPOE_BC, OMCID_UT_EXC_DHCP, OMCID_UT_EXC_PPPOE };
	const struct omci_map *g = &ctx->api.qos.gemctp;
	struct gpe_lan_exception_cfg_751 l;
	for (u32 i = 0; i < 3u; i++) {
		u32 q[5] = { rows[i], 0, 0, 0, 0 };   /* {index} -> {index, queue, snooping, no_exception_policer, remove_meta} */
		if (omci_api_issue(ctx, OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_GET, q, sizeof q) != 0 || q[2] != 1u ||
		    q[1] < OMCID_UT_EXC_QUEUE_LO || q[1] > OMCID_UT_EXC_QUEUE_HI)
			return false;
	}
	memset(&l, 0, sizeof l);
	l.lan_port_index = OMCID_UT_LAN_PORT;
	if (omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_GET, &l, sizeof l) != 0 || l.exception_profile >= 8u)
		return false;
	for (u32 i = 0; i < g->n; i++) {
		struct gpe_ani_exception_cfg a = { g->idx[i] & 0xffffu, 0, 0 };   /* the CTP map's value: gem_port_id << 16 | gpix */
		if (omci_api_issue(ctx, OMCID_IOC_GPE_ANI_EXC_CFG_GET, &a, sizeof a) != 0 ||
		    a.ds_exception_profile != OMCID_UT_GEM_PROFILE)
			return false;
	}
	*lan_prof = (u8)l.exception_profile;
	return true;
}

int plat_frame_want(struct plat *p, u32 kinds, bool on)
{
	const u32 set = on ? OMCID_UT_EXC_MASK : 0u, clr = on ? 0u : OMCID_UT_EXC_MASK;
	int rc;
	if (kinds & 1u << PLAT_FR_JOIN)
		return on && p->exc_open ? falcon_said(p->exc_open(p)) : 0;   /* (their bits are always on: omcid_api_gem.c, omcid_api_uni.c) */
	/* read right before every write: a retried write never acts on an earlier answer */
	if (on && !omci_api_router_watch_ready(p->ctx, &p->watch_prof))
		return PLAT_CANNOT;
	/* the router's port's profile (its requests, ingress), then the GEM ports' (the answers, downstream ingress) */
	rc = omci_api_lan_exception_setup(p->ctx, OMCID_LAN_EXC_NO_PORT, p->watch_prof, set, clr, 0, 0);
	if (rc == 0)
		rc = omci_api_lan_exception_setup(p->ctx, OMCID_LAN_EXC_NO_PORT, OMCID_UT_GEM_PROFILE, set, clr, 0, 0);
	return falcon_said(rc);
}

void falcon_frame(struct plat *p, const u8 *d, u32 len, struct plat_frame *f)
{
	u8 h[8] = { 0 };
	u32 hl, i;
	memcpy(h, d, MIN(len, 8u));
	i = h[3] & 31u;
	hl = MIN((h[3] & 0x20u) ? 8u : 4u, len);
	p->exc_buf = d;
	p->exc_len = len;
	f->why = i == OMCID_MCC_EXC_INDEX ? PLAT_FR_JOIN : i == OMCID_UT_EXC_DHCP ? PLAT_FR_DHCP :
		 i == OMCID_UT_EXC_PPPOE || i == OMCID_UT_EXC_PPPOE_BC ? PLAT_FR_PPPOE : PLAT_FR_OTHER;
	f->from_router = !(h[3] & 0xc0u);
	f->port = (u8)(h[1] >> 6);
	f->vid = (h[4] & 0x80u) ? (u16)((h[4] & 15u) << 8 | h[5]) : 4096u;
	f->tags = h[7] == 12 || h[7] == 16 || h[7] == 20 || h[7] == 24 ? (u8)((h[7] - 12u) / 4u) : 255u;
	f->eth = d + hl;
	f->len = len - hl;
}

int plat_frame_pass(struct plat *p)
{
	return p->exc_send ? falcon_said(p->exc_send(p, p->exc_buf, p->exc_len)) : 0;
}
