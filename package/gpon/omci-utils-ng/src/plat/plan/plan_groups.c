/* SPDX-License-Identifier: GPL-2.0-only */
/* plan_groups.c — the multicast core's calls (omcid_mcast.h) on a platform that takes plans: what a join changes becomes plat_group_set and
 * _del. Falcon's own of the same names: plat/falcon/omcid_api_mcast.c */
#include "omcid.h"
#include "omcid_mcast.h"
#include "omcid_plat.h"
#include "plat_plan.h"
#include <string.h>

/* the core names the address table of a VLAN by a number of 8 bits; 0 = untagged */
static u16 g_vid[256];
int omci_api_vlan_fid_add(struct omci_ctx *ctx, u32 *v)
{
	(void)ctx;
	for (u32 i = 1; i < ARRAY_LEN(g_vid); i++)
		if (!g_vid[i] || g_vid[i] == *v) {
			g_vid[i] = (u16)*v;
			*v = i;
			return 0;
		}
	return OMCI_API_ERROR;
}

/* the ports are the MIB's Ethernet UNIs; the plan's one router port is the first */
int omci_api_mc_filter_set(struct omci_ctx *ctx, u8 fid, bool include, u32 bridge, u8 port_map, bool v6, const u8 *da, const struct omci_mc_src *src, u32 n)
{
	static u8 from[OMCI_MC_SRC_MAX][16];
	static const u8 any[16];
	struct plat_group g = { .vid = g_vid[fid], .v6 = v6, .exclude = !include, .nsrc = n, .src = (const u8 (*)[16])from };
	(void)bridge;
	if (!(port_map & 1u))
		return 0;
	memcpy(g.addr, da, v6 ? 16 : 4);
	memset(from, 0, sizeof from);
	for (u32 i = 0; i < n; i++) {
		memcpy(from[i], src[i].ip, v6 ? 16 : 4);
		if (include && !memcmp(from[i], any, sizeof any)) {     /* any source */
			g.exclude = true;
			g.nsrc = 0;
			break;
		}
	}
	return plat_group_set(ctx->plat, &g);
}

int omci_api_mc_port_set(struct omci_ctx *ctx, u32 dir, bool add, u8 port, u8 fid, bool v6, const u8 *da)
{
	struct plat_group g = { .vid = g_vid[fid], .v6 = v6, .exclude = true };
	if (port || dir == MC_DIR_US)                           /* (a report reaches the OLT by the plan: every multicast frame does) */
		return 0;
	memcpy(g.addr, da, v6 ? 16 : 4);
	return add ? plat_group_set(ctx->plat, &g) : plat_group_del(ctx->plat, &g);
}

int  omci_api_mc_exception_queue_set(struct omci_ctx *ctx) { (void)ctx; return 0; }                 /* plat_frame_want did it */
int  omci_api_mc_vlan_unaware_set(struct omci_ctx *ctx, u32 en) { (void)ctx; (void)en; return 0; }   /* the group's `vid` says it */
const char *omci_api_mc_request_name(u32 cmd) { (void)cmd; return NULL; }
