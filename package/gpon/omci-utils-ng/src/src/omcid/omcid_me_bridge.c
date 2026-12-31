/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_uni.h"
#include "omcid_place.h" /* omcid_bridge_pmapper_resolve's contract */
#include "omcid_overlay.h" /* a LOCAL bridge port is not counted for the OLT */
#include "omcid_mcast.h" /* map 22: a multicast GEM IW TP's GEM port network CTP */
#include "omcid_qos.h"   /* the LAN ports' colours, the GEM port network CTPs' map */
#include "omcid_misc.h"  /* the ME 49 filter APIs + the ME 79 preassign */
#include "omcid_persona.h" /* the model's bytes in the module's own companion (46) */
#include "base/base.h"
#include <string.h>


/* ==================================================== what the core remembers of a bridge ====================== */
/* its index (omcid_map.c), its settings as the last update had them, and in which directions GEM ports run in it (ctx->api.bridge) */

static int bridge_idx_get(struct omci_ctx *ctx, u16 bridge_me_id, u32 *bridge_idx)
{
	return omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, bridge_me_id, bridge_idx) == OMCI_API_SUCCESS
		? OMCI_API_SUCCESS : OMCI_API_ERROR;
}

static const struct omci_bridge_data *bridge_data(struct omci_ctx *ctx, u32 bridge_idx)
{
	return ctx->api.bridge[bridge_idx].valid ? &ctx->api.bridge[bridge_idx] : NULL;
}

void omci_api_mac_bridge_direction_set(struct omci_ctx *ctx, u32 bridge_idx, u8 dir)
{
	if (ctx && bridge_idx < ARRAY_LEN(ctx->api.bridge))
		ctx->api.bridge[bridge_idx].direction |= dir;
}

/* =================================================== 45 MAC bridge service profile ======================== */
static const struct me_attr msbp_attrs[] = {
	{ .number = 1,  .size = 1, .offset = 0,  .readable = 1, .writable = 1, .name = "Spanning tree ind" },
	{ .number = 2,  .size = 1, .offset = 1,  .readable = 1, .writable = 1, .name = "Learning ind" },
	{ .number = 3,  .size = 1, .offset = 2,  .readable = 1, .writable = 1, .name = "Port bridging ind" },
	{ .number = 4,  .size = 2, .offset = 3,  .readable = 1, .writable = 1, .name = "Priority" },
	{ .number = 5,  .size = 2, .offset = 5,  .readable = 1, .writable = 1, .name = "Max age" },
	{ .number = 6,  .size = 2, .offset = 7,  .readable = 1, .writable = 1, .name = "Hello time" },
	{ .number = 7,  .size = 2, .offset = 9,  .readable = 1, .writable = 1, .name = "Forward delay" },
	{ .number = 8,  .size = 1, .offset = 11, .readable = 1, .writable = 1, .name = "Unknown MAC address discard" },
	{ .number = 9,  .size = 1, .offset = 12, .readable = 1, .writable = 1, .name = "MAC learning depth" },
	{ .number = 10, .size = 4, .offset = 13, .readable = 1, .writable = 1, .name = "Dynamic filtering ageing time" },
};

static void msbp_learning(struct omci_ctx *ctx, struct mib *mib, u16 me_id, bool learning)
{
	struct omci_port_learn l[128];   /* (as many as there are bridge ports' rows) */
	u32 n = 0;
	for (struct me *p = learning ? mib_me_next(mib, 47, NULL) : NULL; p && n < ARRAY_LEN(l); p = mib_me_next(mib, 47, p)) {
		u32 bp, gpix;
		if (get_be16(p->data) != me_id)
			continue;
		if (!p->data[23] || omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, p->instance, &bp) != OMCI_API_SUCCESS)
			continue;
		l[n] = (struct omci_port_learn){ .bp = bp & 0xffffu, .gem = -1, .learn = p->data[3] != 6, .depth = p->data[23] };
		if (p->data[3] == 5) {
			if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, get_be16(p->data + 4), &gpix) != OMCI_API_SUCCESS)
				continue;
			l[n].gem = (s32)(gpix & 0xffffu);
		}
		n++;
	}
	omci_api_bridge_learning(ctx, l, n);
}

static enum omci_result msbp_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	struct omci_bridge_data *b;
	u32 idx = 0;
	int rc;
	if (bridge_idx_get(ctx, me->instance, &idx) != OMCI_API_SUCCESS)
		return OMCI_MR_PROC_ERR;
	b = &ctx->api.bridge[idx];
	b->learning_ind = d[1];
	b->port_bridging_ind = d[2];
	b->unknown_mac_discard = d[11];
	b->mac_learning_depth = d[12];
	b->valid = 1;
	rc = omci_api_bridge_set(ctx, idx, b, get_be32(d + 13));
	msbp_learning(ctx, mib, me->instance, rc == 0 && d[1] == 1);
	return rc == 0 ? OMCI_MR_OK : OMCI_MR_PROC_ERR;
}

static void msbp_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u32 idx = 0;
	if (bridge_idx_get(ctx, me->instance, &idx) != OMCI_API_SUCCESS)
		return;
	ctx->api.bridge[idx].direction = 0;
	ctx->api.bridge[idx].valid = 0;
	(void)omci_map_id_remove(ctx, OMCI_MAP_MACBRIDGE, me->instance);
	(void)mib_me_delete(mib, 46, me->instance);
}

static int msbp_begin(struct omci_ctx *ctx, u16 me_id)
{
	const bool internal = me_id == 0x8000u;
	u32 idx = 7u;
	if ((internal ? omci_map_explicit(ctx, OMCI_MAP_MACBRIDGE, me_id, idx) : omci_map_id_map(ctx, OMCI_MAP_MACBRIDGE, me_id, &idx)) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	omci_api_bridge_begin(ctx, idx, internal);
	return OMCI_API_SUCCESS;
}

static enum omci_result msbp_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result result = OMCI_MR_OK;
	dp_sbc_parse(me->cls, req, me->data);
	if (msbp_begin(ctx, me->instance) != 0)
		result = OMCI_MR_PROC_ERR;
	if (result == OMCI_MR_OK)
		result = msbp_update(ctx, mib, me);
	if (result == OMCI_MR_OK) {
		struct me *bcd = mib_me_create(mib, 46, me->instance, NULL);
		if (!bcd)
			result = OMCI_MR_PROC_ERR;
		else   /* the model's bytes in the module's own companion (omcid_persona.c THE MODULE'S OWN COMPANIONS) */
			omcid_persona_companion_lay(mib, bcd, bcd->data);
	}
	if (result != OMCI_MR_OK) {
		(void)mib_me_delete(mib, me->class_id, me->instance);   /* its shutdown (msbp_shutdown) runs there */
		dp_create_rsp(rsp, result, 0);
		return result;
	}
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/* ================================================ 46 MAC bridge configuration data ========================== */
static const struct me_attr mbcd_attrs[] = {
	{ .number = 1, .size = 6, .offset = 0,  .readable = 1, .writable = 0, .name = "Bridge MAC address" },
	{ .number = 2, .size = 2, .offset = 6,  .readable = 1, .writable = 0, .name = "Bridge priority" },
	{ .number = 3, .size = 8, .offset = 8,  .readable = 1, .writable = 0, .name = "Designated root" },
	{ .number = 4, .size = 4, .offset = 16, .readable = 1, .writable = 0, .name = "Root path cost" },
	{ .number = 5, .size = 1, .offset = 20, .readable = 1, .writable = 0, .name = "Bridge port count" },
	{ .number = 6, .size = 2, .offset = 21, .readable = 1, .writable = 0, .name = "Root port num" },
	{ .number = 7, .size = 2, .offset = 23, .readable = 1, .writable = 0, .name = "Hello time" },
	{ .number = 8, .size = 2, .offset = 25, .readable = 1, .writable = 0, .name = "Forward delay" },
};

static int mbcd_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	struct me *parent = mib_me_find(mib, 45, me->instance);
	u32 idx = 0;
	u8 count;
	if (!parent)
		return -11;
	memcpy(data + 6, parent->data + 3, 2);
	if (bridge_idx_get(ctx, me->instance, &idx) != OMCI_API_SUCCESS)
		return -13;
	count = omci_api_bridge_ports_count(ctx, idx);
	/* the overlay's LOCAL ports are the GPE's but never the OLT's — the count it reads is its own */
	for (struct me *p = mib_me_next(mib, 47, NULL); p; p = mib_me_next(mib, 47, p)) {
		u16 here = get_be16(p->data), his = here;
		u8 b[2];
		if (omcid_overlay_is_local(47, p->instance)) {
			if (here == me->instance && count)
				count--;
			continue;
		}
		/* ... and a port the module joined to the router's bridge is counted in the bridge the OLT put it in */
		if (omcid_overlay_olt_value(47, p->instance, 1, b, sizeof b))
			his = get_be16(b);
		if (here != his && here == me->instance && count)
			count--;
		else if (here != his && his == me->instance)
			count++;
	}
	data[20] = count;
	return 0;
}

/* ============================================ 47 MAC bridge port configuration data ========================== */
static const struct me_attr mbpcd_attrs[] = {
	{ .number = 1,  .size = 2, .offset = 0,  .readable = 1, .writable = 1, .name = "Bridge id pointer" },
	{ .number = 2,  .size = 1, .offset = 2,  .readable = 1, .writable = 1, .name = "Port num" },
	{ .number = 3,  .size = 1, .offset = 3,  .readable = 1, .writable = 1, .name = "TP type" },
	{ .number = 4,  .size = 2, .offset = 4,  .readable = 1, .writable = 1, .name = "TP pointer" },
	{ .number = 5,  .size = 2, .offset = 6,  .readable = 1, .writable = 1, .name = "Port priority" },
	{ .number = 6,  .size = 2, .offset = 8,  .readable = 1, .writable = 1, .name = "Port path cost" },
	{ .number = 7,  .size = 1, .offset = 10, .readable = 1, .writable = 1, .name = "Port spanning tree ind" },
	{ .number = 8,  .size = 1, .offset = 11, .readable = 1, .writable = 1, .name = "Deprecated 1" },
	{ .number = 9,  .size = 1, .offset = 12, .readable = 1, .writable = 1, .name = "Deprecated 2" },
	{ .number = 10, .size = 6, .offset = 13, .readable = 1, .writable = 0, .name = "Port MAC address" },
	{ .number = 11, .size = 2, .offset = 19, .readable = 1, .writable = 1, .name = "Outbound TD pointer" },
	{ .number = 12, .size = 2, .offset = 21, .readable = 1, .writable = 1, .name = "Inbound TD pointer" },
	{ .number = 13, .size = 1, .offset = 23, .readable = 1, .writable = 1, .name = "MAC learning depth" },
};

static int bp_idx_get_or_map(struct omci_ctx *ctx, u16 me_id, u32 *bp_idx)
{
	int rc = omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, bp_idx);
	if (rc != OMCI_API_NOT_FOUND)
		return rc;
	if (me_id == 0x081Fu) {
		*bp_idx = 31u;
		return omci_map_explicit(ctx, OMCI_MAP_MACBRIDGEPORT, 0x081Fu, 31u);
	}
	return omci_map_id_map(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, bp_idx);
}

/* what stands behind a bridge port, by its TP type and pointer. NOTHING: what the pointer names is not there (yet), or the type is none */
static void bp_side(struct omci_ctx *ctx, u32 bridge_idx, u16 bp_me_id, u8 tp_type, u16 tp_ptr, struct omci_bp_side *s)
{
	u32 x = 0;
	memset(s, 0, sizeof *s);
	s->both_ways = ctx->api.bridge[bridge_idx].direction == 3;
	switch (tp_type) {
	case 1: case 7: case 11:
		if ((tp_type == 1 ? omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, tp_ptr, &s->lan) :
				    omcid_uni_map_index_get(tp_type == 7 ? OMCID_UNI_MAP_XDSL : OMCID_UNI_MAP_VEIP, tp_ptr, &s->lan)) != OMCI_API_SUCCESS)
			return;
		s->owner = omcid_place_lan_owner(ctx, bp_me_id);
		s->coloured = omcid_color_marking_get(ctx, 1, (u8)s->lan, &s->colour_us) == OMCI_API_SUCCESS &&
			      omcid_color_marking_get(ctx, 2, (u8)s->lan, &s->colour_ds) == OMCI_API_SUCCESS;
		s->kind = OMCI_BP_UNI;
		return;
	case 3:
		if (omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, tp_ptr, &s->mapper) != OMCI_API_SUCCESS)
			return;
		for (u8 lan = 0; lan < ARRAY_LEN(ctx->api.color_marking_us); lan++)
			if (omci_map_id_get(ctx, OMCI_MAP_PPTPETHUNI, &x, lan) == OMCI_API_SUCCESS) {
				(void)omcid_color_marking_get(ctx, 1, lan, &s->colour_us);
				(void)omcid_color_marking_get(ctx, 2, lan, &s->colour_ds);
				s->kind = OMCI_BP_MAPPER;
				return;
			}
		return;
	case 4:
		s->kind = OMCI_BP_HOST;
		return;
	case 5:
		if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, tp_ptr, &x) != OMCI_API_SUCCESS)
			return;
		s->gem = x & 0xffffu;
		s->kind = OMCI_BP_GEM;
		return;
	case 6: {
		u32 ctp = 0;
		if (omci_mcast_map22_get(tp_ptr, &ctp) != OMCI_API_SUCCESS ||
		    omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, ctp, &x) != OMCI_API_SUCCESS)
			return;
		s->gem = x & 0xffffu;
		s->gem_port = x >> 16;
		s->kind = OMCI_BP_MC_GEM;
		return;
	}
	case 0xFF:
		s->kind = OMCI_BP_INTERNAL;
		return;
	default:
		return;
	}
}

/* the port is written: the compile re-runs the port the placement names when another holds the LAN. (No colours, and nothing after them, for a LAN
 * beyond the four) */
static void bp_bound(struct omci_ctx *ctx, u16 bp_me_id, const struct omci_bp_side *s)
{
	if (s->kind == OMCI_BP_UNI && s->owner && s->coloured)
		omcid_place_lan_bound(ctx, bp_me_id);
}

static void bp_rewire(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id, u8 tp_type, u16 tp_ptr)
{
	struct omci_bp_side s;
	u32 bridge_idx = 0, bp = 0;
	if (bridge_idx_get(ctx, bridge_me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return;
	bp_side(ctx, bridge_idx, bp_me_id, tp_type, tp_ptr, &s);
	if (s.kind == OMCI_BP_NOTHING && tp_type != 11)
		return;
	if ((tp_type == 3 ? omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, bp_me_id, &bp) : bp_idx_get_or_map(ctx, bp_me_id, &bp)) != OMCI_API_SUCCESS)
		return;
	omci_api_bridge_port_side(ctx, bridge_idx, bp, &s);
	bp_bound(ctx, bp_me_id, &s);
}

static void mbpcd_bridge_walker(struct omci_ctx *ctx, struct mib *mib, u16 bridge_me_id)
{
	u32 seen = 0;
	for (struct me *p = mib_me_next(mib, 47, NULL); p && seen < 16u; p = mib_me_next(mib, 47, p)) {
		const u8 tp = p->data[3];
		if (get_be16(p->data) != bridge_me_id)
			continue;
		seen++;
		if (tp == 1 || tp == 4 || tp == 7 || tp == 11)
			bp_rewire(ctx, bridge_me_id, p->instance, tp, get_be16(p->data + 4));
	}
}

int omcid_bridge_port_update(struct omci_ctx *ctx, u16 me_id, const u8 *d, bool joined_only4, bool joined_only6)
{
	struct omci_bp p = { .me_id = me_id, .td_in = get_be16(d + 21), .td_out = get_be16(d + 19), .depth = d[23],
			     .joined_only4 = joined_only4, .joined_only6 = joined_only6 };
	int rc = bridge_idx_get(ctx, get_be16(d), &p.bridge);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	p.again = omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &p.bp) == OMCI_API_SUCCESS;
	rc = bp_idx_get_or_map(ctx, me_id, &p.bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	bp_side(ctx, p.bridge, me_id, d[3], get_be16(d + 4), &p.side);
	p.of = bridge_data(ctx, p.bridge);
	omci_api_bridge_port_set(ctx, &p);
	bp_bound(ctx, me_id, &p.side);
	if (d[3] == 3 || d[3] == 0xFF)
		omci_api_mac_bridge_direction_set(ctx, p.bridge, 3);
	return p.of ? OMCI_API_SUCCESS : OMCI_API_ERROR;
}

static enum omci_result mbpcd_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	if (omcid_bridge_port_update(ctx, me->instance, d, true, true) != 0)
		return OMCI_MR_PROC_ERR;
	if (d[3] == 3)
		mbpcd_bridge_walker(ctx, mib, get_be16(d));
	return OMCI_MR_OK;
}


static u32 iphost_filter_list = 0xffffffffu;
static u8 iphost_held[6];
static bool iphost_held_ok;

static void iphost_macs(u8 mac[12])
{
	if (iphost_held_ok && iphost_filter_list != 0xffffffffu)
		memcpy(mac, iphost_held, 6);
	else
		(void)omcid_iphost_netdev_mac(mac);
	memset(mac + 6, 0xff, 6);
}

static int iphost_filter_add(struct omci_ctx *ctx, struct mib *mib, u16 bridge_me_id, u16 me_id)
{
	static const u8 f[10] = { 1, 1, 1, 1, 1, 1, 1, 1, 0, 1 };
	u8 mac[12];
	u32 list_out = 0xffffffffu;
	(void)omcid_bridge_iphost_follow(ctx, mib);   /* (nothing when no list is held or the MAC is the same; a failure keeps it) */
	iphost_macs(mac);
	for (u32 i = 0; i < 2u; i++) {
		if (omci_api_mac_bridge_port_filter_table_entry_add(ctx, me_id, iphost_filter_list, mac + 6u * i,
								    &list_out) != 0)
			return -1;
		if (i == 0) {
			memcpy(iphost_held, mac, 6);
			iphost_held_ok = true;
		}
		if (iphost_filter_list != list_out &&
		    omci_api_mac_bridge_port_filter_assign(ctx, me_id, bridge_me_id, list_out, 0, 3) != 0)
			return -1;
		iphost_filter_list = list_out;
	}
	return omci_api_mac_bridge_port_filter_preassign_table_update(ctx, me_id, f) != 0 ? -1 : 0;
}

static int iphost_filter_remove(struct omci_ctx *ctx, u16 bridge_me_id, u16 me_id)
{
	u8 mac[12];
	u32 list = iphost_filter_list, list_out = 0xffffffffu;
	iphost_macs(mac);
	for (u32 i = 0; i < 2u; i++) {
		u8 mode;
		if (omci_api_mac_bridge_port_filter_table_entry_remove(ctx, me_id, list, mac + 6u * i, &list_out) != 0)
			return -1;
		if (list == list_out)
			continue;
		iphost_filter_list = list_out;
		list = list_out + 1u == 0 ? 0 : list_out;
		mode = list_out + 1u == 0 ? 0 : 3;
		if (omci_api_mac_bridge_port_filter_assign(ctx, me_id, bridge_me_id, list, 0, mode) != 0)
			return -1;
	}
	if (iphost_filter_list == 0xffffffffu)
		iphost_held_ok = false;          /* the list emptied: it holds no host MAC any more */
	return 0;
}

static int iphost_assign_all(struct omci_ctx *ctx, struct mib *mib, u32 list, u8 mode)
{
	for (struct me *m = mib ? mib_me_next(mib, 47, NULL) : NULL; m; m = mib_me_next(mib, 47, m))
		if (m->data[3] == 4 && omci_api_mac_bridge_port_filter_assign(ctx, m->instance, get_be16(m->data), list, 0, mode) != 0)
			return -1;
	return 0;
}

int omcid_bridge_iphost_follow(struct omci_ctx *ctx, struct mib *mib)
{
	u8 now[6];
	u32 list = iphost_filter_list, out = 0xffffffffu;
	u16 any = 0xffffu;
	if (!iphost_held_ok || list == 0xffffffffu)
		return 0;                        /* no IP-host filter is made: the next port's add takes the netdev's MAC */
	if (omcid_iphost_netdev_mac(now) != 0)
		return -2;                       /* the netdev's MAC not read: never a change to a MAC nobody read; the list keeps its own */
	if (!memcmp(now, iphost_held, 6))
		return 0;
	for (struct me *m = mib ? mib_me_next(mib, 47, NULL) : NULL; m; m = mib_me_next(mib, 47, m))
		if (m->data[3] == 4) {
			any = m->instance;
			break;
		}
	if (omci_api_mac_bridge_port_filter_table_entry_add(ctx, any, list, now, &out) != 0)
		return -1;
	if (omci_api_mac_bridge_port_filter_table_entry_remove(ctx, any, list, iphost_held, &out) != 0)
		return -1;                       /* (the held MAC stays: the next ifup swaps again; the new one's row is found) */
	memcpy(iphost_held, now, 6);
	if (out != list) {
		const bool empty = out == 0xffffffffu;
		iphost_filter_list = out;
		iphost_held_ok = !empty;
		if (iphost_assign_all(ctx, mib, empty ? 0 : out, empty ? 0 : 3) != 0)
			return -1;
	}
	return 1;
}

u32 omcid_bridge_iphost_list_get(void) { return iphost_filter_list; }
void omcid_bridge_iphost_list_set(u32 v) { iphost_filter_list = v; }

static void mbpcd_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u32 bp = 0;
	u8 olt[2];
	if (me->data[3] == 4)
		(void)iphost_filter_remove(ctx, get_be16(me->data), me->instance);
	omcid_misc_bp_children_teardown(ctx, mib, me->instance);
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me->instance, &bp) != OMCI_API_SUCCESS)
		return;
	omci_api_bridge_port_clear(ctx, me->instance, bp, me->data[3] == 6 && omcid_overlay_is_local(47, me->instance),
				   omcid_overlay_olt_value(47, me->instance, 1, olt, sizeof olt));
	(void)omci_map_index_remove(ctx, OMCI_MAP_MACBRIDGEPORT, bp);
}

static enum omci_result mbpcd_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result result;
	dp_sbc_parse(me->cls, req, me->data);
	result = mbpcd_update(ctx, mib, me);
	if (result == OMCI_MR_OK)
		result = omcid_misc_bp_children_create(ctx, mib, me->instance);
	if (result != OMCI_MR_OK) {
		(void)mib_me_delete(mib, me->class_id, me->instance);   /* its shutdown (mbpcd_shutdown) runs there */
		dp_create_rsp(rsp, result, 0);
		return result;
	}
	if (me->data[3] == 4)
		(void)iphost_filter_add(ctx, mib, get_be16(me->data), me->instance);
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/* ================================================== 130 IEEE 802.1p mapper service profile ================== */
static const struct me_attr d1pm_attrs[] = {
	{ .number = 1,  .size = 2,  .offset = 0,  .readable = 1, .writable = 1, .name = "TP pointer" },
	{ .number = 2,  .size = 2,  .offset = 2,  .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 0" },
	{ .number = 3,  .size = 2,  .offset = 4,  .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 1" },
	{ .number = 4,  .size = 2,  .offset = 6,  .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 2" },
	{ .number = 5,  .size = 2,  .offset = 8,  .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 3" },
	{ .number = 6,  .size = 2,  .offset = 10, .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 4" },
	{ .number = 7,  .size = 2,  .offset = 12, .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 5" },
	{ .number = 8,  .size = 2,  .offset = 14, .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 6" },
	{ .number = 9,  .size = 2,  .offset = 16, .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 7" },
	{ .number = 10, .size = 1,  .offset = 18, .readable = 1, .writable = 1, .name = "Unmarked frame option" },
	{ .number = 11, .size = 24, .offset = 19, .readable = 1, .writable = 1, .name = "DSCP to P-bit mapping" },
	{ .number = 12, .size = 1,  .offset = 43, .readable = 1, .writable = 1, .name = "Default P-bit assumption" },
	{ .number = 13, .size = 1,  .offset = 44, .readable = 1, .writable = 1, .name = "TP type" },
};

static enum omci_result d1pm_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec_mask)
{
	u16 tp_ptr = get_be16(d);
	bool bad;
	(void)me;
	if (d[18] > 1)
		*exec_mask |= 0x0040u;    /* attr 10 */
	if (d[44] > 6)
		*exec_mask |= 0x0008u;    /* attr 13 */
	switch (d[44]) {
	case 0:  bad = tp_ptr != 0xffffu; break;
	case 1:  bad = !mib_me_find(mib, 11, tp_ptr); break;
	case 2:  bad = !mib_me_find(mib, 134, tp_ptr); break;
	case 3:  bad = !mib_me_find(mib, 286, tp_ptr); break;
	case 4:  bad = !mib_me_find(mib, 98, tp_ptr); break;
	case 5:  bad = !mib_me_find(mib, 91, tp_ptr); break;
	case 6:  bad = !mib_me_find(mib, 162, tp_ptr); break;
	default: bad = true; break;
	}
	if (bad)
		*exec_mask |= 0x8008u;
	return OMCI_MR_OK;
}

static void d1pm_walker(struct omci_ctx *ctx, struct mib *mib, u16 me_id)
{
	u16 bridge[8], port[8];
	u32 n = 0;
	for (struct me *p = mib_me_next(mib, 47, NULL); p && n < 8u; p = mib_me_next(mib, 47, p)) {
		if (p->data[3] != 3 || get_be16(p->data + 4) != me_id)
			continue;
		bridge[n] = get_be16(p->data);
		port[n] = p->instance;
		n++;
	}
	for (u32 k = 0; k < n; k++) {
		u32 seen = 0;
		for (struct me *p = mib_me_next(mib, 47, NULL); p && seen < 16u; p = mib_me_next(mib, 47, p)) {
			const u8 tp = p->data[3];
			if (get_be16(p->data) != bridge[k])
				continue;
			seen++;
			if (tp == 3)
				bp_rewire(ctx, bridge[k], port[k], 3, me_id);
			else if (tp == 1 || tp == 7 || tp == 11)
				bp_rewire(ctx, bridge[k], p->instance, tp, get_be16(p->data + 4));
		}
	}
}

#define D1PM_OPEN_MAX 16u
static u16 d1pm_open[D1PM_OPEN_MAX];
static u32 d1pm_nopen;

/* the GEM port of each priority, 0xffff = none, or a pointer that names none (yet): then false */
static bool d1pm_gems(struct omci_ctx *ctx, const u8 *d, u32 gpix[8])
{
	bool all = true;
	for (u32 i = 0; i < 8; i++) {
		const u16 p = (u16)get_be16(d + 2 + 2 * i);
		u32 x;
		gpix[i] = 0xffffu;
		if (p == 0xffffu)
			continue;
		if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, p, &x) == OMCI_API_SUCCESS)
			gpix[i] = x;
		else
			all = false;
	}
	return all;
}

static void d1pm_note(u16 id, bool open)
{
	u32 k;
	for (k = 0; k < d1pm_nopen && d1pm_open[k] != id; k++)
		;
	if (open && k == d1pm_nopen && d1pm_nopen < D1PM_OPEN_MAX)
		d1pm_open[d1pm_nopen++] = id;
	else if (!open && k < d1pm_nopen)
		d1pm_open[k] = d1pm_open[--d1pm_nopen];
}

u32 omcid_bridge_pmapper_resolve(struct omci_ctx *ctx, struct mib *mib)
{
	u32 n = 0;
	for (u32 k = d1pm_nopen; k-- > 0;) {
		struct me *me = mib_me_find(mib, 130, d1pm_open[k]);
		u32 gpix[8], pm;
		if (!me) {
			d1pm_note(d1pm_open[k], false);
			continue;
		}
		if (!d1pm_gems(ctx, me->data, gpix))
			continue;
		if (omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, me->instance, &pm) == OMCI_API_SUCCESS &&
		    omci_api_pmapper_has(ctx, pm, gpix)) {   /* another path filled the row meanwhile: nothing to re-run */
			d1pm_note(d1pm_open[k], false);
			continue;
		}
		(void)omcid_me_refresh(ctx, mib, me);   /* its update: the mapper row with every GEM, the bridge ports re-wired */
		n++;
	}
	return n;
}

static enum omci_result d1pm_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	u32 pm = 0, gpix[8];
	d1pm_note(me->instance, !d1pm_gems(ctx, d, gpix));
	if (!ctx || d[44] != 0)
		return OMCI_MR_PROC_ERR;
	if (omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, me->instance, &pm) == OMCI_API_NOT_FOUND &&
	    omci_map_id_map(ctx, OMCI_MAP_DOT1PMAPPER, me->instance, &pm) != OMCI_API_SUCCESS)
		return OMCI_MR_PROC_ERR;
	omci_api_pmapper_set(ctx, pm, gpix, d[18], d + 19, d[43]);
	d1pm_walker(ctx, mib, me->instance);
	return OMCI_MR_OK;
}

static void d1pm_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u32 pm = 0;
	(void)mib;
	if (omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, me->instance, &pm) != OMCI_API_SUCCESS)
		return;
	omci_api_pmapper_clear(ctx, pm);
	(void)omci_map_index_remove(ctx, OMCI_MAP_DOT1PMAPPER, pm);
}

/* ================================================================================ the static me_class tables = */
static const struct me_class me_msbp = {
	.class_id = 45, .name = "MAC bridge service profile",
	.attrs = msbp_attrs, .nattr = (u8)ARRAY_LEN(msbp_attrs), .data_size = 17,
	.sbc_mask = 0xFFC0,   /* set-by-create attrs 1-10 (DATA: model prop 'S' on every attribute) */
	.update = msbp_update,
	.shutdown_ex = msbp_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = msbp_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class me_mbcd = {
	.class_id = 46, .name = "MAC bridge configuration data",
	.attrs = mbcd_attrs, .nattr = (u8)ARRAY_LEN(mbcd_attrs), .data_size = 27,
	.sbc_mask = 0,        /* ONU-created by ME 45 (the vendor's class has Set + Get only) */
	.update = NULL,
	.data_read = mbcd_data_read,
	.actions = {
		[OMCI_ACT_SET] = dp_set,       /* every attribute read-only -> ATTR_FAILED, as the generic set */
		[OMCI_ACT_GET] = omcid_me_getters_get,
	},
};

static const struct me_class me_mbpcd = {
	.class_id = 47, .name = "MAC bridge port configuration data",
	.attrs = mbpcd_attrs, .nattr = (u8)ARRAY_LEN(mbpcd_attrs), .data_size = 24,
	.sbc_mask = 0xFF88,   /* set-by-create attrs 1-9, 13 (DATA: model prop 'S') */
	.update = mbpcd_update,
	.shutdown_ex = mbpcd_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = mbpcd_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class me_d1pm = {
	.class_id = 130, .name = "IEEE 802.1p mapper service profile",
	.attrs = d1pm_attrs, .nattr = (u8)ARRAY_LEN(d1pm_attrs), .data_size = 45,
	.sbc_mask = 0xFFD8,   /* set-by-create attrs 1-10, 12, 13 (DATA: model prop 'S'; attr 11 DSCP map is RW only) */
	.validate = d1pm_validate,
	.update = d1pm_update,
	.shutdown_ex = d1pm_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class *const bridge_classes[] = { &me_msbp, &me_mbcd, &me_mbpcd, &me_d1pm };

/* registered, not auto-instantiated (ME 46 is created by ME 45); its state lives in ctx->api (the base group's hook) */
static void bridge_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	d1pm_nopen = 0;
}

static const struct omcid_group bridge_group = { "bridge", bridge_classes, (u32)ARRAY_LEN(bridge_classes), NULL, 0,
						 bridge_reset };
OMCID_GROUP(bridge_group);
