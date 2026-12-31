/* SPDX-License-Identifier: GPL-2.0-only */
#include "plat/falcon/falcon.h"
#include "omcid_qos.h"   /* the QoS group's TD records + meter calls the bridge-port meter legs use */
#include "omcid_uni.h"   /* the UNI group's LAN-port table helpers */
#include "omcid_misc.h"
#include "base/base.h"
#include <string.h>

/* ===================================================================================== generic table access == */
static u32 table_xlen(u32 size)
{
	return size <= (u32)sizeof(struct gpe_table_entry) - 16u ? 16u + size : (u32)sizeof(struct gpe_table_entry);
}

int omci_api_table_read(struct omci_ctx *ctx, u32 id, u32 idx, u32 size, struct gpe_table_entry *e)
{
	memset(e, 0, sizeof *e);
	e->id = id;
	e->instance = id >= OMCID_GPE_PE_TABLE_MIN ? 1u : 0u;
	e->index = idx;
	return omci_api_issue(ctx, OMCID_IOC_GPE_TABLE_ENTRY_GET, e, table_xlen(size));
}

int omci_api_table_write(struct omci_ctx *ctx, u32 size, struct gpe_table_entry *e)
{
	e->instance = e->id >= OMCID_GPE_PE_TABLE_MIN ? 0x3Fu : 0u;
	return omci_api_issue(ctx, OMCID_IOC_GPE_TABLE_ENTRY_SET, e, table_xlen(size));
}

/* ============================================================ the well-known multicast forwarding entries == */

#define OMCID_IOC_GPE_SHORT_FWD_DELETE          0x80540511u
#define OMCID_IOC_GPE_LONG_FWD_DELETE           0x8030050eu
#define OMCID_IOC_GPE_SHORT_FWD_IPV4_MC_PORT_MODIFY 0x801c052eu
#define OMCID_IOC_GPE_LONG_FWD_IPV6_MC_PORT_MODIFY  0x80240538u
#define OMCID_SZ_SHORT_FWD_DELETE   32u
#define OMCID_SZ_LONG_FWD_DELETE    48u
#define OMCID_SZ_IPV4_MC_PORT_MOD   28u
#define OMCID_SZ_IPV6_MC_PORT_MOD   36u

struct gpe_ipv4_mc_port_modify {
	u32 dir;
	u32 bridge_index;
	u32 port_map_index;
	u32 port_add;
	u32 fid;
	u32 igmp;
	u8  ip[4];
};
struct gpe_ipv6_mc_port_modify {
	u32 dir;
	u32 bridge_index;
	u32 port_map_index;
	u32 fid;
	u32 igmp;
	u8  ip[16];
};

static const u8 wk_ipv4[16][5] = {
	{ 0xe0, 0x00, 0x00, 0x01, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x02, 0x02 },
	{ 0xe0, 0x00, 0x00, 0x16, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x16, 0x02 },
	{ 0xe0, 0x00, 0x00, 0x04, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x04, 0x02 },
	{ 0xe0, 0x00, 0x00, 0x05, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x05, 0x02 },
	{ 0xe0, 0x00, 0x00, 0x06, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x06, 0x02 },
	{ 0xe0, 0x00, 0x00, 0x09, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x09, 0x02 },
	{ 0xe0, 0x00, 0x00, 0x0d, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x0d, 0x02 },
	{ 0xe0, 0x00, 0x01, 0x01, 0x01 },
	{ 0xe0, 0x00, 0x01, 0x01, 0x02 },
};
static const u8 wk_ipv6[12][18] = {
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x02, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x01, 0x00 },
};
static const u8 wk_mac[6][6] = {
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x00 },
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x03 },
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x0e },
	{ 0x03, 0x00, 0x00, 0x00, 0x00, 0x01 },
	{ 0x09, 0x00, 0x1b, 0xff, 0xff, 0xff },
	{ 0x09, 0x00, 0x4e, 0x00, 0x00, 0x02 },
};

static int wk_mac_delete(struct omci_ctx *ctx, u32 bridge_idx, const u8 mac[6])
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.data[0] = (u32)mac[2] << 24 | (u32)mac[3] << 16 | (u32)mac[4] << 8 | mac[5];
	e.data[1] = (bridge_idx & 7u) << 24 | (u32)mac[0] << 8 | mac[1];
	e.data[2] = 0x00200081u;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SHORT_FWD_DELETE, &e, OMCID_SZ_SHORT_FWD_DELETE);
}

static void wk_entries_delete(struct omci_ctx *ctx, u32 bridge_idx)
{
	struct gpe_table_entry e;
	for (u32 i = 0; i < 16u; i++) {
		memset(&e, 0, sizeof e);
		e.data[0] = (u32)wk_ipv4[i][0] << 24 | (u32)wk_ipv4[i][1] << 16 | (u32)wk_ipv4[i][2] << 8 | wk_ipv4[i][3];
		e.data[1] = ((bridge_idx & 7u) | 0x40u) << 24;
		e.data[2] = 0x81u;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_SHORT_FWD_DELETE, &e, OMCID_SZ_SHORT_FWD_DELETE);
	}
	for (u32 i = 0; i < 12u; i++) {
		memset(&e, 0, sizeof e);
		e.instance = bridge_idx & 0xffu;
		memcpy(&e.data[4], wk_ipv6[i], 16);
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_LONG_FWD_DELETE, &e, OMCID_SZ_LONG_FWD_DELETE);
	}
	for (u32 i = 0; i < 6u; i++)
		(void)wk_mac_delete(ctx, bridge_idx & 0xffu, wk_mac[i]);
}

static int wk_ipv4_port_modify(struct omci_ctx *ctx, u32 bridge_idx, u32 slot, u32 port_add, u32 igmp, u32 dir,
			       const u8 ip[4])
{
	struct gpe_ipv4_mc_port_modify m;
	memset(&m, 0, sizeof m);
	m.dir = dir & 0xffu;
	m.bridge_index = bridge_idx & 0xffu;
	m.port_map_index = slot & 0xffu;
	m.port_add = port_add & 0xffu;
	m.fid = 0;
	m.igmp = igmp & 0xffu;
	memcpy(m.ip, ip, 4);
	return omci_api_issue(ctx, OMCID_IOC_GPE_SHORT_FWD_IPV4_MC_PORT_MODIFY, &m, OMCID_SZ_IPV4_MC_PORT_MOD);
}

static void wk_entries_add(struct omci_ctx *ctx, u32 bridge_idx, u32 slot)
{
	struct gpe_ipv6_mc_port_modify m6;
	for (u32 i = 0; i < 16u; i++)
		(void)wk_ipv4_port_modify(ctx, bridge_idx, slot, 1, 0, wk_ipv4[i][4], wk_ipv4[i]);
	for (u32 i = 0; i < 12u; i++) {
		memset(&m6, 0, sizeof m6);
		m6.dir = wk_ipv6[i][16];
		m6.bridge_index = bridge_idx & 0xffu;
		m6.port_map_index = slot;
		m6.fid = 0;
		m6.igmp = 0;
		memcpy(m6.ip, wk_ipv6[i], 16);
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_LONG_FWD_IPV6_MC_PORT_MODIFY, &m6, OMCID_SZ_IPV6_MC_PORT_MOD);
	}
	for (u32 i = 0; i < 6u; i++)
		(void)omci_api_mac_mc_port_modify(ctx, bridge_idx, slot, 1, 0, wk_mac[i]);
}

/* ============================================================================= bridge table (PE 76) helpers == */
static int bridge_init(struct omci_ctx *ctx, u32 bridge_idx, bool internal)
{
	struct gpe_table_entry e;
	int ret;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BR_FLOODING_EN, 0);
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++)
		gte_bridge_egress_set(&e, i, internal ? i : 127u);
	ret = omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE, &e);
	wk_entries_delete(ctx, bridge_idx);
	return ret;
}

static int bridge_get(struct omci_ctx *ctx, u32 bridge_idx, u8 port[OMCID_BRIDGE_FLOOD_SLOTS])
{
	struct gpe_table_entry e;
	u32 en;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	en = gte_get(&e, BR_FLOODING_EN);
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++) {
		port[i] = (u8)gte_bridge_egress_get(&e, i);
		if (en & (1u << i))
			port[i] |= 0x80u;
	}
	return OMCI_API_SUCCESS;
}

static int bridge_flooding_modify(struct omci_ctx *ctx, bool is_uni, u8 lan_port, u32 bridge_idx, u32 bp_idx)
{
	struct gpe_table_entry e;
	u32 s, last, en;
	int empty = -1, ret;
	if (is_uni && lan_port >= OMCID_GPE_MAX_UNI)
		return OMCI_API_ERROR;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	s = is_uni ? lan_port : OMCID_GPE_MAX_UNI;
	last = is_uni ? lan_port : OMCID_BRIDGE_FLOOD_SLOTS - 1u;
	en = gte_get(&e, BR_FLOODING_EN);
	for (u32 i = s; i <= last; i++) {
		if (en & (1u << i)) {
			if (gte_bridge_egress_get(&e, i) == bp_idx)
				return OMCI_API_SUCCESS;
			continue;
		}
		empty = (int)i;
		break;
	}
	if (empty < 0)
		return OMCI_API_ERROR;
	gte_bridge_egress_set(&e, (u32)empty, bp_idx & 0xffu);
	gte_set(&e, BR_FLOODING_EN, en | (1u << empty));
	ret = omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE, &e);
	wk_entries_add(ctx, bridge_idx, (u32)empty);
	return ret;
}

/* bridge port `bp`'s flooding slots in bridge `bridge_idx` cleared (egress index 127,
 * the enable off: as bridge_init leaves a slot). The vendor's program only ever adds a slot: a port whose ME 47 names another bridge stayed in
 * the flooding list of the one it left, so frames of that bridge were still offered to it — and to whichever port got its index
 * after its delete. One read, a write only where a slot is cleared */
static void bridge_flood_leave(struct omci_ctx *ctx, u32 bridge_idx, u32 bp)
{
	struct gpe_table_entry e;
	u32 en, was;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return;
	en = was = gte_get(&e, BR_FLOODING_EN);
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++)
		if ((en & (1u << i)) && gte_bridge_egress_get(&e, i) == bp) {
			gte_bridge_egress_set(&e, i, 127u);
			en &= ~(1u << i);
		}
	if (en == was)
		return;
	gte_set(&e, BR_FLOODING_EN, en);
	(void)omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE, &e);
}

static void lan_slot_take(struct omci_ctx *ctx, u8 lan, u32 bridge_idx)
{
	for (u32 b = 0; b < OMCID_GPE_MAX_BRIDGES; b++) {
		struct gpe_table_entry e;
		u32 en;
		if (b == bridge_idx || omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, b, OMCID_GPE_SZ_BRIDGE, &e) != 0)
			continue;
		en = gte_get(&e, BR_FLOODING_EN);
		if (!(en & (1u << lan)))
			continue;
		gte_bridge_egress_set(&e, lan, 127u);
		gte_set(&e, BR_FLOODING_EN, en & ~(1u << lan));
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE, &e);
	}
}

/* ======================================================================== bridge-port table (PE 65) helpers == */
static int bp_read(struct omci_ctx *ctx, u32 bp_idx, struct gpe_table_entry *e)
{
	return omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp_idx, OMCID_GPE_SZ_BRIDGE_PORT, e) != 0
		? OMCI_API_ERROR : OMCI_API_SUCCESS;
}

static void bp_update_owned(struct gpe_table_entry *e)
{
	gte_set(e, BP_TP_TYPE, 0);              /* the TP-type helpers */
	gte_set(e, BP_TP_POINTER, 0);
	gte_set(e, BP_METER_ID_EGRESS, 0);      /* bp_meter_add, both directions */
	gte_set(e, BP_METER_EGRESS_EN, 0);
	gte_set(e, BP_METER_ID_INGRESS, 0);
	gte_set(e, BP_METER_INGRESS_EN, 0);
	gte_set(e, BP_INGRESS_COLOR, 0);        /* the UNI-like and p-mapper helpers */
	gte_set(e, BP_LEARNING_EN, 0);          /* the four calls after the switch */
	gte_set(e, BP_LOCAL_SWITCHING, 0);
	gte_set(e, BP_UUC_FLOOD_DIS, 0);
	gte_set(e, BP_UMC_FLOOD_DIS, 0);
	gte_set(e, BP_UMC_FLOOD_DIS_IPV6, 0);
}

static int bridge_port_add(struct omci_ctx *ctx, u32 bp_idx, u32 bridge_idx, const struct gpe_table_entry *keep)
{
	struct gpe_table_entry e;
	if (keep) {
		e = *keep;
		bp_update_owned(&e);
	} else {
		memset(&e, 0, sizeof e);
	}
	e.id = OMCID_GPE_TBL_BRIDGE_PORT;
	e.index = bp_idx;
	gte_set(&e, BP_VALID, 1);
	gte_set(&e, BP_BRIDGE_INDEX, bridge_idx);
	gte_set(&e, BP_FORWARDING_METHOD, 0);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0 ? OMCI_API_ERROR : OMCI_API_SUCCESS;
}

static int bridge_port_delete(struct omci_ctx *ctx, u32 bp_idx)
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.id = OMCID_GPE_TBL_BRIDGE_PORT;
	e.index = bp_idx;
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0 ? OMCI_API_ERROR : OMCI_API_SUCCESS;
}

/* ---- a frame whose source address cannot be learned
 * The chip drops it (and counts it) while its constant lrn_full_fwd is 0, the vendor's value: with the address table full (one
 * table for all bridges), whoever comes last is cut off, though the OLT set no limit. At 1 the frame goes on, as in any bridge. But the chip does
 * not tell a full table from a port that has reached its limit, so at 1 no limit holds. Hence: 0 while a port that frames come in by has a limit
 * (bp_limit_holds), else 1, and 0 in doubt. It goes to 0 before a limit's row is written, and to 1 only when a change is complete
 * (omci_api_full_fwd_follow). The chip reads the word for each frame, so it may change under traffic. */

/* do frames come in by this port? A LAN's frames come in by the one port its row names: any other port on that LAN (a second UNI's bridge
 * beside the router's) sees none, nor does a port that is gone. Every other port does; one that cannot be read, too */
static bool bp_frames_come(struct omci_ctx *ctx, u32 bp)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp, &e) != OMCI_API_SUCCESS)
		return true;
	if (!gte_get(&e, BP_VALID))
		return false;
	if (gte_get(&e, BP_TP_TYPE) != 0 ||
	    omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, gte_get(&e, BP_TP_POINTER), OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return true;
	return gte_get(&e, LP_IW_INDEX) == bp;
}

/* THE ONE ANSWER: does a port that frames come in by have a limit? By the rows as they are now */
static bool bp_limit_holds(struct omci_ctx *ctx)
{
	const u32 *w = ctx->plat->bp_limited;
	for (u32 bp = 0; bp < 32u * ARRAY_LEN(ctx->plat->bp_limited); bp++)
		if ((w[bp / 32u] >> (bp % 32u) & 1u) && bp_frames_come(ctx, bp))
			return true;
	return false;
}

static int full_fwd_write(struct omci_ctx *ctx, u32 sce[OMCID_SCE_CONSTANTS_WORDS], bool on)
{
	int rc;
	sce[OMCID_SCE_LRN_FULL_FWD_WORD] = on;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sce, OMCID_SCE_CONSTANTS_SIZE);
	ctx->plat->full_fwd = rc != 0 ? FULL_FWD_DOUBT : on ? FULL_FWD_ON : FULL_FWD_OFF;
	return rc;
}

int omci_api_full_fwd_set(struct omci_ctx *ctx, u32 sce[OMCID_SCE_CONSTANTS_WORDS])
{
	if (!ctx || !ctx->plat)
		return omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sce, OMCID_SCE_CONSTANTS_SIZE);
	return full_fwd_write(ctx, sce, !bp_limit_holds(ctx));
}

/* the word made so. A request that fails is tried again at the next change */
static void full_fwd_make(struct omci_ctx *ctx, bool on)
{
	u32 sce[OMCID_SCE_CONSTANTS_WORDS] = { 0 };
	if (ctx->plat->full_fwd == (on ? FULL_FWD_ON : FULL_FWD_OFF) ||
	    (on && ctx->plat->full_fwd == FULL_FWD_UNKNOWN))   /* (the start writes it, omcid_startup.c) */
		return;
	if (omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sce, OMCID_SCE_CONSTANTS_SIZE) == 0)
		(void)full_fwd_write(ctx, sce, on);
}

/* a change is complete: the bridge ports' limits, what stands behind them and the LAN's own port are as they stay */
void omci_api_full_fwd_follow(struct omci_ctx *ctx)
{
	if (ctx && ctx->plat)
		full_fwd_make(ctx, !bp_limit_holds(ctx));
}

/* a limit's row is about to be written (on), or has gone */
static void bp_limited_set(struct omci_ctx *ctx, u32 bp, bool on)
{
	if (!ctx || !ctx->plat || bp / 32u >= ARRAY_LEN(ctx->plat->bp_limited))
		return;
	if (!on) {
		ctx->plat->bp_limited[bp / 32u] &= ~(1u << (bp % 32u));
		return;
	}
	ctx->plat->bp_limited[bp / 32u] |= 1u << (bp % 32u);
	if (ctx->plat->full_fwd != FULL_FWD_OFF && bp_frames_come(ctx, bp))
		full_fwd_make(ctx, false);
}

void omci_api_bp_limits_gone(struct omci_ctx *ctx)
{
	if (!ctx || !ctx->plat)
		return;
	memset(ctx->plat->bp_limited, 0, sizeof ctx->plat->bp_limited);
	omci_api_full_fwd_follow(ctx);
}

static int bp_learning_limitation_modify(struct omci_ctx *ctx, u32 bp_idx, u8 learning_ind, u8 depth)
{
	struct gpe_table_entry e;
	u32 limit = learning_ind ? (depth ? depth : 0x3ffu) : 0x3ffu;
	if (limit < 0x3ffu)
		bp_limited_set(ctx, bp_idx, true);
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LEARNING_LIMIT, bp_idx, OMCID_GPE_SZ_LEARNING_LIMIT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LL_LEARNING_LIMIT, limit);
	if (omci_api_table_write(ctx, OMCID_GPE_SZ_LEARNING_LIMIT, &e) != 0)
		return OMCI_API_ERROR;
	if (limit >= 0x3ffu)
		bp_limited_set(ctx, bp_idx, false);
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_LEARNING_EN, learning_ind);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_local_switching_modify(struct omci_ctx *ctx, u32 bp_idx, u8 port_bridging_ind)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_LOCAL_SWITCHING, port_bridging_ind);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_uuc_mac_flood_modify(struct omci_ctx *ctx, u32 bp_idx, u8 unknown_mac_discard)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_UUC_FLOOD_DIS, unknown_mac_discard ? 1u : 0u);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_umc_mac_flood_modify(struct omci_ctx *ctx, u32 bp_idx, u8 flag1, u8 flag2)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_UMC_FLOOD_DIS, flag1 ? 1u : 0u);
	gte_set(&e, BP_UMC_FLOOD_DIS_IPV6, flag2 ? 1u : 0u);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_tp_modify(struct omci_ctx *ctx, u32 bp_idx, u32 tp_type, u32 tp_pointer)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_TP_TYPE, tp_type);
	gte_set(&e, BP_TP_POINTER, tp_pointer);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_ingress_color_marking_modify(struct omci_ctx *ctx, u32 bp_idx, u8 color_marking)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_INGRESS_COLOR, color_marking);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_meter_set(struct omci_ctx *ctx, u32 bp_idx, bool ingress, u8 idx, u8 enable)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	if (ingress) {
		gte_set(&e, BP_METER_ID_INGRESS, idx);
		gte_set(&e, BP_METER_INGRESS_EN, enable);
	} else {
		gte_set(&e, BP_METER_ID_EGRESS, idx);
		gte_set(&e, BP_METER_EGRESS_EN, enable);
	}
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_meter_delete(struct omci_ctx *ctx, u32 bp_idx, u16 me_id, bool ingress)
{
	u32 meter;
	enum omci_map_type t = ingress ? OMCI_MAP_BP_INGRESS_METER : OMCI_MAP_BP_EGRESS_METER;
	int rc = bp_meter_set(ctx, bp_idx, ingress, 0, 0);
	if (rc != 0)
		return rc;
	rc = omci_map_index_get(ctx, t, me_id, &meter);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	(void)omci_api_traffic_descriptor_meter_detach(ctx, (u8)meter);
	(void)omci_api_meter_delete(ctx, (u8)meter);
	(void)omci_map_id_remove(ctx, t, me_id);
	return OMCI_API_SUCCESS;
}

static int bp_meter_add(struct omci_ctx *ctx, u32 bp_idx, u16 me_id, u16 td_ptr, bool ingress)
{
	u32 td, meter = 0;
	struct omci_qos_td rec;
	int rc = omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, td_ptr, &td);
	if (rc != OMCI_API_SUCCESS) {
		(void)bp_meter_delete(ctx, bp_idx, me_id, ingress);
		return rc;
	}
	rc = omci_api_traffic_descriptor_get(ctx, td, &rec);
	if (rc != 0)
		return rc;
	rc = omci_api_bridge_port_meter_attach(ctx, td, me_id, ingress, &meter);
	if (rc != 0)
		return rc;
	rc = bp_meter_set(ctx, bp_idx, ingress, (u8)(meter & 0xffu), 1);
	if (rc != 0)
		return rc;
	return omci_api_meter_set(ctx, (u16)meter, &rec);
}

/* ========================================================================== GEM-port table (COP) helpers ===== */
static int gem_port_interworking_modify(struct omci_ctx *ctx, u32 gpix, u32 iwo, u8 gem_port_type, u8 port_index)
{
	struct gpe_table_entry e;
	if (!(iwo == 1 || iwo == 5 || iwo == 6))
		return OMCI_API_ERROR;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_INTERWORKING_OPT, iwo);
	gte_set(&e, DSG_GEM_PORT_TYPE, gem_port_type);
	if (iwo == 1) {
		gte_dsg_bp_set(&e, 0, port_index);
		gte_set(&e, DSG_MAX_BRIDGE_INDEX, 0);
	} else if (iwo == 5) {
		gte_set(&e, DSG_LAN_PORT_INDEX, port_index);
	} else {
		bool add = true;
		u32 max = 0;
		if (gte_get(&e, DSG_VALID)) {
			u32 n = gte_get(&e, DSG_MAX_BRIDGE_INDEX) + 1u;
			for (u32 i = 0; i < n; i++)
				if (gte_dsg_bp_get(&e, i) == port_index) {
					add = false;
					break;
				}
			max = n;   /* the max_bridge_index after the append (3-bit field: 8 wraps to 0, see above) */
		}
		if (add) {
			gte_set(&e, DSG_MAX_BRIDGE_INDEX, max);
			gte_dsg_bp_set(&e, gte_get(&e, DSG_MAX_BRIDGE_INDEX), port_index);
		}
	}
	gte_set(&e, DSG_VALID, 1);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e) == 0 ? OMCI_API_SUCCESS : OMCI_API_ERROR;
}

static int gem_port_us_info_get(struct omci_ctx *ctx, u32 gpix, u8 *valid)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	*valid = (u8)gte_get(&e, USG_VALID);
	return OMCI_API_SUCCESS;
}

static int gem_port_ds_ingress_color_marking_modify(struct omci_ctx *ctx, u32 gpix, u8 cm)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_INGRESS_COLOR, cm);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

static int gem_port_us_queue_marking_mode_modify(struct omci_ctx *ctx, u32 gpix, u8 mode)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, USG_QUEUE_MARKING, mode);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
}

/* ===================================================== what the core has decided about a bridge (45), written ==== */
/* a bridge the core has just begun: bridge_init; its result is ignored */
void omci_api_bridge_begin(struct omci_ctx *ctx, u32 bridge_idx, bool internal)
{
	(void)bridge_init(ctx, bridge_idx, internal);
}

/* may this port learn addresses? One that is a GEM port only where that runs upstream: an address learned on a downstream-only GEM port (the
 * broadcast one) would send the frames for it there, and they would be lost */
static bool bp_may_learn(struct omci_ctx *ctx, u32 bp)
{
	struct gpe_table_entry e;
	u8 up = 1;
	if (bp_read(ctx, bp, &e) == OMCI_API_SUCCESS && gte_get(&e, BP_TP_TYPE) == 3)
		(void)gem_port_us_info_get(ctx, gte_get(&e, BP_TP_POINTER), &up);
	return up;
}

int omci_api_bridge_set(struct omci_ctx *ctx, u32 bridge_idx, const struct omci_bridge_data *b, u32 mac_aging_time)
{
	u32 aging = mac_aging_time ? mac_aging_time : 300u;   /* struct sce_aging_time { u32 aging_time; } (DWARF 4 B) */
	u8 port[OMCID_BRIDGE_FLOOD_SLOTS];
	if (bridge_get(ctx, bridge_idx, port) != 0)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++) {
		u32 bp;
		if (!(port[i] & 0x80u))
			continue;
		bp = port[i] & 0x7fu;
		(void)bp_learning_limitation_modify(ctx, bp, b->learning_ind && bp_may_learn(ctx, bp) ? b->learning_ind : 0, b->mac_learning_depth);
		(void)bp_local_switching_modify(ctx, bp, b->port_bridging_ind);
		(void)bp_uuc_mac_flood_modify(ctx, bp, b->unknown_mac_discard);
	}
	return omci_api_issue(ctx, OMCID_IOC_GPE_AGING_TIME_SET, &aging, (u32)sizeof aging);
}

void omci_api_bridge_learning(struct omci_ctx *ctx, const struct omci_port_learn *l, u32 n)
{
	u8 gp_valid = 1;
	for (u32 i = 0; i < n; i++) {
		if (l[i].gem >= 0)
			(void)gem_port_us_info_get(ctx, (u32)l[i].gem, &gp_valid);
		(void)bp_learning_limitation_modify(ctx, l[i].bp, l[i].gem >= 0 ? gp_valid : l[i].learn, l[i].depth);
	}
	omci_api_full_fwd_follow(ctx);
}

/* ================================================================== MAC bridge configuration data (46) ===== */
u8 omci_api_bridge_ports_count(struct omci_ctx *ctx, u32 bridge_idx)
{
	struct gpe_table_entry e;
	u32 k = 0;
	for (u32 i = 0; i < 128u; i++) {
		if (bp_read(ctx, i, &e) != 0)
			continue;
		if (!gte_get(&e, BP_VALID))
			continue;
		if (gte_get(&e, BP_BRIDGE_INDEX) == bridge_idx)
			k++;
	}
	return (u8)k;
}

/* ========================================================= MAC bridge port configuration data (47) — api ==== */
static void side_uni(struct omci_ctx *ctx, u32 bridge_idx, u32 bp, const struct omci_bp_side *s)
{
	if (s->both_ways && s->owner)
		(void)omci_api_lan_port_interworking_modify(ctx, (u16)s->lan, (u8)((s->lan + 16u) << 3), 0, (u8)bp);
	(void)bp_tp_modify(ctx, bp & 0xffffu, 0, s->lan & 0xffffu);
	if (s->owner) {
		if (s->lan < OMCID_GPE_MAX_UNI)
			lan_slot_take(ctx, (u8)s->lan, bridge_idx);
		(void)bridge_flooding_modify(ctx, true, (u8)s->lan, bridge_idx & 0xffffu, bp);
	}
	if (!s->coloured)
		return;
	if (s->owner)
		(void)omci_api_lan_port_queue_marking_modify(ctx, (u16)s->lan, s->colour_ds);
	(void)bp_ingress_color_marking_modify(ctx, bp, s->colour_us);
}

static void side_host(struct omci_ctx *ctx, u32 bridge_idx, u32 bp, const struct omci_bp_side *s)
{
	(void)bp_tp_modify(ctx, bp & 0xffffu, 0, 4);
	(void)bridge_flooding_modify(ctx, false, 0xff, bridge_idx & 0xffffu, bp & 0xffffu);
	if (!s->both_ways)
		return;
	(void)omci_api_lan_port_interworking_modify(ctx, 4, 160, 0, (u8)bp);
	(void)omci_api_lan_port_valid_set(ctx, 4, 1);
	(void)omci_api_lan_port_dot1x_state_set(ctx, 4, 0);
}

static void side_mapper(struct omci_ctx *ctx, u32 bridge_idx, u32 bp, const struct omci_bp_side *s)
{
	struct gpe_table_entry e;
	u32 gpix[8];
	(void)bp_tp_modify(ctx, bp, 2, s->mapper);
	(void)bridge_flooding_modify(ctx, false, 0xff, bridge_idx, bp);
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, s->mapper, OMCID_GPE_SZ_PMAPPER, &e) == 0 &&
	    gte_get(&e, PM_VALID)) {
		for (u32 i = 0; i < 8; i++)
			gpix[i] = gte_pm_itp_get(&e, i);
		for (u32 i = 0; i < 8; i++) {
			if (gpix[i] == 255u)
				continue;
			(void)gem_port_interworking_modify(ctx, gpix[i] & 0xffffu, 6, 0, (u8)bp);
			(void)gem_port_ds_ingress_color_marking_modify(ctx, gpix[i], 3);
			(void)gem_port_us_queue_marking_mode_modify(ctx, gpix[i], s->colour_us);
		}
	}
	(void)bp_ingress_color_marking_modify(ctx, bp, s->colour_ds);
}

static bool side_gem(struct omci_ctx *ctx, u32 bridge_idx, u32 bp, const struct omci_bp_side *s)
{
	u8 gp_valid = 1;
	(void)gem_port_interworking_modify(ctx, s->gem, 6, 0, (u8)bp);
	(void)bp_tp_modify(ctx, bp, 3, s->gem);
	(void)gem_port_us_info_get(ctx, s->gem, &gp_valid);
	(void)bridge_flooding_modify(ctx, false, 0xff, bridge_idx, bp);
	return gp_valid == 1;
}

static bool side_mc_gem(struct omci_ctx *ctx, u32 bp, const struct omci_bp_side *s)
{
	struct gpe_gem_port g;
	memset(&g, 0, sizeof g);
	g.gem_port_id = s->gem_port;
	if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_GET, &g, (u32)sizeof g) != 0)
		return false;
	g.gem_port_is_mc = 1;
	(void)omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_SET, &g, (u32)sizeof g);
	(void)gem_port_interworking_modify(ctx, s->gem, 6, 1, (u8)bp);
	(void)bp_tp_modify(ctx, bp & 0xffffu, 3, s->gem);
	return true;
}

static void bp_side_set(struct omci_ctx *ctx, u32 bridge_idx, u32 bp, const struct omci_bp_side *s)
{
	switch (s->kind) {
	case OMCI_BP_UNI:    side_uni(ctx, bridge_idx, bp, s); break;
	case OMCI_BP_HOST:   side_host(ctx, bridge_idx, bp, s); break;
	case OMCI_BP_MAPPER: side_mapper(ctx, bridge_idx, bp, s); break;
	case OMCI_BP_INTERNAL:
		(void)bridge_flooding_modify(ctx, true, 2, bridge_idx, bp);
		(void)bp_tp_modify(ctx, bp, 1, 0);
		break;
	default:
		break;
	}
}

void omci_api_bridge_port_side(struct omci_ctx *ctx, u32 bridge_idx, u32 bp, const struct omci_bp_side *s)
{
	bp_side_set(ctx, bridge_idx, bp, s);
	omci_api_full_fwd_follow(ctx);
}

void omci_api_bridge_port_set(struct omci_ctx *ctx, const struct omci_bp *p)
{
	struct gpe_table_entry old;
	bool learns = true, tv = false;
	const bool keep = p->again && bp_read(ctx, p->bp, &old) == OMCI_API_SUCCESS && gte_get(&old, BP_VALID);
	if (keep && gte_get(&old, BP_BRIDGE_INDEX) != p->bridge)
		bridge_flood_leave(ctx, gte_get(&old, BP_BRIDGE_INDEX), p->bp);
	(void)bridge_port_add(ctx, p->bp, p->bridge, keep ? &old : NULL);
	(void)bp_meter_add(ctx, p->bp, p->me_id, p->td_in, true);
	(void)bp_meter_add(ctx, p->bp, p->me_id, p->td_out, false);
	if (p->side.kind == OMCI_BP_GEM)
		learns = side_gem(ctx, p->bridge, p->bp, &p->side);
	else if (p->side.kind == OMCI_BP_MC_GEM)
		learns = !(tv = side_mc_gem(ctx, p->bp, &p->side));
	else
		bp_side_set(ctx, p->bridge, p->bp, &p->side);
	if (p->of) {
		(void)bp_learning_limitation_modify(ctx, p->bp, learns ? p->of->learning_ind : 0, p->depth);
		(void)bp_local_switching_modify(ctx, p->bp, p->of->port_bridging_ind);
		(void)bp_uuc_mac_flood_modify(ctx, p->bp, p->of->unknown_mac_discard);
		(void)bp_umc_mac_flood_modify(ctx, p->bp, tv && p->joined_only4, tv && p->joined_only6);
	}
	omci_api_full_fwd_follow(ctx);
}

static void gem_port_bp_unlist(struct omci_ctx *ctx, u32 bp)
{
	struct gpe_table_entry b, e;
	u32 gpix, n, w = 0, keep[8];
	if (bp_read(ctx, bp, &b) != OMCI_API_SUCCESS || !gte_get(&b, BP_VALID) || gte_get(&b, BP_TP_TYPE) != 3)
		return;
	gpix = gte_get(&b, BP_TP_POINTER);
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0 || !gte_get(&e, DSG_VALID) ||
	    gte_get(&e, DSG_INTERWORKING_OPT) != 6)
		return;
	n = gte_get(&e, DSG_MAX_BRIDGE_INDEX) + 1u;
	for (u32 i = 0; i < n; i++)
		if (gte_dsg_bp_get(&e, i) != bp)
			keep[w++] = gte_dsg_bp_get(&e, i);
	if (w == n)
		return;   /* (not listed: nothing to take out) */
	for (u32 i = 0; i < 8u; i++)
		gte_dsg_bp_set(&e, i, i < w ? keep[i] : 0);
	gte_set(&e, DSG_MAX_BRIDGE_INDEX, w ? w - 1u : 0);
	if (!w)
		gte_set(&e, DSG_VALID, 0);
	(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

void omci_api_bridge_port_clear(struct omci_ctx *ctx, u16 me_id, u32 bp, bool own_tv, bool joined)
{
	struct gpe_table_entry e;
	if (own_tv)
		gem_port_bp_unlist(ctx, bp);
	/* a port the module joined to the router's bridge leaves its flooding list with its delete: the OLT never put it there */
	if (joined && bp_read(ctx, bp, &e) == OMCI_API_SUCCESS && gte_get(&e, BP_VALID))
		bridge_flood_leave(ctx, gte_get(&e, BP_BRIDGE_INDEX), bp);
	(void)bp_meter_delete(ctx, bp, me_id, true);
	(void)bp_meter_delete(ctx, bp, me_id, false);
	if (bridge_port_delete(ctx, bp) == OMCI_API_SUCCESS)
		bp_limited_set(ctx, bp, false);
	omci_api_full_fwd_follow(ctx);
}

/* ============================================================= IEEE 802.1p mapper service profile (130) ==== */
static int pmapper_add(struct omci_ctx *ctx, u32 pm, const u32 gpix[8], u8 unmarked, u8 default_pcp, u8 dscp_idx)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, PM_VALID, 1);
	for (u32 i = 0; i < 8; i++)
		gte_pm_itp_set(&e, i, gpix[i]);
	gte_set(&e, PM_UNMARKED_OPT, unmarked);
	gte_set(&e, PM_DEFAULT_PCP, default_pcp);
	gte_set(&e, PM_DSCP_TABLE_PTR, dscp_idx);
	(void)omci_api_table_write(ctx, OMCID_GPE_SZ_PMAPPER, &e);
	return OMCI_API_SUCCESS;
}

static int pmapper_remove(struct omci_ctx *ctx, u32 pm)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e) != 0)
		return OMCI_API_ERROR;
	e.data[0] = e.data[1] = e.data[2] = 0;
	(void)omci_api_table_write(ctx, OMCID_GPE_SZ_PMAPPER, &e);
	return OMCI_API_SUCCESS;
}

static u8 dscp_profile_create(struct omci_ctx *ctx, const u8 map[24])
{
	u8 free_idx = 255;
	for (u32 i = 0; i < OMCID_DSCP_PROFILES; i++) {
		struct omci_dscp_profile *p = &ctx->api.dscp[i];
		if (p->ref == 0) {
			if (free_idx == 255)
				free_idx = (u8)i;
		} else if (memcmp(map, p->map, 24) == 0) {
			p->ref++;
			return (u8)i;
		}
	}
	if (free_idx == 255)
		return 255;
	ctx->api.dscp[free_idx].ref = 1;
	memcpy(ctx->api.dscp[free_idx].map, map, 24);
	for (u32 g = 0; g < 64; g++) {
		u32 bit = g * 3u;
		u8 v = 0;
		if (map[bit / 8u] & (0x80u >> (bit % 8u)))
			v |= 4;
		bit++;
		if (map[bit / 8u] & (0x80u >> (bit % 8u)))
			v |= 2;
		bit++;
		if (map[bit / 8u] & (0x80u >> (bit % 8u)))
			v |= 1;
		ctx->api.pcp[free_idx][g] = v;
	}
	return free_idx;
}

static void dscp_profile_delete(struct omci_ctx *ctx, u8 profile)
{
	if (profile < OMCID_DSCP_PROFILES && ctx->api.dscp[profile].ref)
		ctx->api.dscp[profile].ref--;
}

static int dscp_profile_add(struct omci_ctx *ctx, u8 profile, const u8 pcp[64])
{
	struct gpe_table_entry e;
	for (u32 i = 0; i < 64; i++) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_DSCP_DECODING, ((u32)profile << 6) | i,
					OMCID_GPE_SZ_DSCP_DECODING, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, DSCP_PCP, pcp[i]);
		gte_set(&e, DSCP_COLOR, 0);
		gte_set(&e, DSCP_DE, 0);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DSCP_DECODING, &e);
	}
	return OMCI_API_SUCCESS;
}

static void pmapper_dscp_ref_set(struct omci_ctx *ctx, u32 pm, u8 profile)
{
	u8 old;
	if (pm >= OMCID_GPE_PMAPPER_TABLE_SIZE)
		return;
	old = ctx->api.pmapper_dscp_ref[pm];
	ctx->api.pmapper_dscp_ref[pm] = profile < OMCID_DSCP_PROFILES ? (u8)(profile + 1u) : 0u;
	if (old)
		dscp_profile_delete(ctx, (u8)(old - 1u));
}

void omci_api_pmapper_set(struct omci_ctx *ctx, u32 pm, const u32 gpix[8], u8 unmarked_frame_opt, const u8 dscp_prio_map[24],
			  u8 default_priority_marking)
{
	u8 profile = 0;
	if (unmarked_frame_opt == 0) {
		profile = dscp_profile_create(ctx, dscp_prio_map);
		if (profile < OMCID_DSCP_PROFILES)
			(void)dscp_profile_add(ctx, profile, ctx->api.pcp[profile]);
		/* else the vendor's daemon logs "no more free dscp entries" and writes 255 & 7 */
		pmapper_dscp_ref_set(ctx, pm, profile);
	} else {
		pmapper_dscp_ref_set(ctx, pm, 255);
	}
	(void)pmapper_add(ctx, pm, gpix, unmarked_frame_opt, default_priority_marking, profile);
}

/* does the mapper's row already hold these GEM ports (0xffff: none asked for)? */
bool omci_api_pmapper_has(struct omci_ctx *ctx, u32 pm, const u32 gpix[8])
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e) != 0 || !gte_get(&e, PM_VALID))
		return false;
	for (u32 i = 0; i < 8; i++)
		if (gpix[i] != 0xffffu && gte_pm_itp_get(&e, i) != (gpix[i] & 0xffu))
			return false;
	return true;
}

void omci_api_pmapper_clear(struct omci_ctx *ctx, u32 pm)
{
	struct gpe_table_entry e;
	(void)omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e);
	pmapper_dscp_ref_set(ctx, pm, 255);
	(void)pmapper_remove(ctx, pm);
}
