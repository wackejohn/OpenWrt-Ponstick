/* SPDX-License-Identifier: GPL-2.0-only */
/* plan_handlers.c — WHAT EVERY PLATFORM THAT TAKES PLANS LINKS, AND NONE READS. The handlers of the forwarding entities (bridges, GEM ports,
 * queues, VLAN rules, multicast) call, one by one, functions that also drive a chip that is set up entity by entity. For a chip that takes
 * the finished plan there is nothing to drive in them: they stand here, once for all such platforms, and ask a platform for nothing but its
 * router ports. (The joins' own calls are in plan_groups.c.)
 *
 *   part 1   functions that only drive: they do nothing.
 *   part 2   functions that drive AND decide or remember something the core needs: here is that half alone. It is the core's, and moves
 *            there function by function; no platform changes when it does.
 */
#include "omcid_equip.h"
#include "omcid_lct.h"
#include "omcid_mcast.h"
#include "omcid_mcc.h"
#include "omcid_misc.h"
#include "omcid_overlay.h"
#include "omcid_place.h"
#include "omcid_pm.h"
#include "omcid_qos.h"
#include "omcid_uni.h"
#include "omcid_vlan.h"
#include "plat_plan.h"
#include "base/base.h"
#include <string.h>

/* ################################################################################# part 1: they only drive ######################## */
int  omci_api_onu2_g_update(struct omci_ctx *ctx, u16 me_id, u8 security_mode, u8 cur_conn_mode, u16 prio_queue_scale)
{ (void)ctx; (void)me_id; (void)security_mode; (void)cur_conn_mode; (void)prio_queue_scale; return 0; }
int  omci_api_onu2_g_destroy(struct omci_ctx *ctx, u16 me_id) { (void)ctx; (void)me_id; return 0; }
void omcid_equip_api_reset(void) { }
int  omci_api_mib_destroy_tail(struct omci_ctx *ctx) { (void)ctx; return 0; }
u32  omci_api_issue_failed(u32 *cmd) { if (cmd) *cmd = 0; return 0; }

int  omci_api_tcont_create(struct omci_ctx *ctx, u16 me_id, u16 policy) { (void)ctx; (void)me_id; (void)policy; return 0; }
int  omci_api_gal_ethernet_profile_update(struct omci_ctx *ctx, u16 me_id, u16 max) { (void)ctx; (void)me_id; (void)max; return 0; }
int  omci_api_gal_ethernet_profile_destroy(struct omci_ctx *ctx, u16 me_id) { (void)ctx; (void)me_id; return 0; }
int  omci_api_ani_pcp_set(struct omci_ctx *ctx, u8 enable) { (void)ctx; (void)enable; return 0; }
int  omci_api_traffic_scheduler_create(struct omci_ctx *ctx, u16 me_id, u16 tcont_ptr, u16 sched_ptr, u8 policy, u8 weight)
{ (void)ctx; (void)me_id; (void)tcont_ptr; (void)sched_ptr; (void)policy; (void)weight; return 0; }
int  omci_api_traffic_scheduler_update(struct omci_ctx *ctx, u16 me_id, u16 tcont_ptr, u16 sched_ptr, u8 policy, u8 weight)
{ (void)ctx; (void)me_id; (void)tcont_ptr; (void)sched_ptr; (void)policy; (void)weight; return 0; }
int  omci_api_traffic_scheduler_destroy(struct omci_ctx *ctx, u16 me_id) { (void)ctx; (void)me_id; return 0; }
int  omci_api_priority_queue_update(struct omci_ctx *ctx, u16 me_id, const struct omci_pq_params *p) { (void)ctx; (void)me_id; (void)p; return 0; }
int  omci_api_priority_queue_destroy(struct omci_ctx *ctx, u16 me_id) { (void)ctx; (void)me_id; return 0; }

void omci_api_bridge_begin(struct omci_ctx *ctx, u32 bridge, bool internal) { (void)ctx; (void)bridge; (void)internal; }
int  omci_api_bridge_set(struct omci_ctx *ctx, u32 bridge, const struct omci_bridge_data *b, u32 ageing) { (void)ctx; (void)bridge; (void)b; (void)ageing; return 0; }
void omci_api_bridge_learning(struct omci_ctx *ctx, const struct omci_port_learn *l, u32 n) { (void)ctx; (void)l; (void)n; }
void omci_api_bridge_port_set(struct omci_ctx *ctx, const struct omci_bp *p) { (void)ctx; (void)p; }
void omci_api_bridge_port_side(struct omci_ctx *ctx, u32 bridge, u32 bp, const struct omci_bp_side *s) { (void)ctx; (void)bridge; (void)bp; (void)s; }
void omci_api_bridge_port_clear(struct omci_ctx *ctx, u16 me_id, u32 bp, bool own_tv, bool joined) { (void)ctx; (void)me_id; (void)bp; (void)own_tv; (void)joined; }
void omci_api_pmapper_set(struct omci_ctx *ctx, u32 mapper, const u32 gem[8], u8 unmarked, const u8 dscp_map[24], u8 default_pcp)
{ (void)ctx; (void)mapper; (void)gem; (void)unmarked; (void)dscp_map; (void)default_pcp; }
void omci_api_pmapper_clear(struct omci_ctx *ctx, u32 mapper) { (void)ctx; (void)mapper; }
/* has the mapper these GEM ports already? There is no row, so there is none to write again */
bool omci_api_pmapper_has(struct omci_ctx *ctx, u32 mapper, const u32 gem[8]) { (void)ctx; (void)mapper; (void)gem; return true; }
/* how many ports the bridge has: those of the maps */
u8 omci_api_bridge_ports_count(struct omci_ctx *ctx, u32 bridge)
{
	struct me *bp = NULL;
	u32 n = 0, x;
	while ((bp = mib_me_next(ctx->mib, 47, bp)) != NULL)
		n += omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, get_be16(bp->data), &x) == OMCI_API_SUCCESS && x == bridge &&
		     omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, bp->instance, &x) == OMCI_API_SUCCESS;
	return (u8)n;
}
int  omci_api_mac_bridge_port_filter_preassign_table_destroy(struct omci_ctx *ctx, u16 me_id) { (void)ctx; (void)me_id; return 0; }
int  omci_api_mac_bridge_port_bridge_table_data_destroy(struct omci_ctx *ctx, u16 me_id) { (void)ctx; (void)me_id; return 0; }
int  omci_api_dot1_rate_limiter_update(struct omci_ctx *ctx, u16 me_id) { (void)ctx; (void)me_id; return 0; }

int  omci_api_ext_vlan_rules_close(struct omci_ctx *ctx, u32 key, u8 ds, u32 k) { (void)ctx; (void)key; (void)ds; (void)k; return 0; }
int  omci_api_ext_vlan_tag_oper_table_clear(struct omci_ctx *ctx, u16 me_id, u8 ds_mode) { (void)ctx; (void)me_id; (void)ds_mode; return 0; }
int  omci_api_ext_vlan_tag_oper_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 entry, u8 ds_mode)
{ (void)ctx; (void)me_id; (void)entry; (void)ds_mode; return 0; }
int  omci_api_sce_common_ip_handling(struct omci_ctx *ctx, u8 en) { (void)ctx; (void)en; return 0; }
int  omci_api_vlan_filter_set(struct omci_ctx *ctx, u16 me_id, u32 bp, const struct omci_vlan_filter *f) { (void)ctx; (void)me_id; (void)bp; (void)f; return 0; }
int  omci_api_vlan_filter_clear(struct omci_ctx *ctx, u16 me_id, const u32 *bp) { (void)ctx; (void)me_id; (void)bp; return 0; }
int  omci_api_vlan_no_gems(struct omci_ctx *ctx, u32 key) { (void)ctx; (void)key; return 0; }
int  omci_api_vlan_gem(struct omci_ctx *ctx, u32 key, u32 gem, bool up, bool down, bool alone)
{ (void)ctx; (void)key; (void)gem; (void)up; (void)down; (void)alone; return 0; }
int  omci_api_vlan_mapper(struct omci_ctx *ctx, u32 key, u32 mapper, bool down) { (void)ctx; (void)key; (void)mapper; (void)down; return 0; }
int  omci_api_ext_vlan_action_add(struct omci_ctx *ctx, u32 key, u8 ds, u32 entry, const u8 a[EVA_SIZE])
{ (void)ctx; (void)key; (void)ds; (void)entry; (void)a; return 0; }
int  omci_api_ext_vlan_rules_open(struct omci_ctx *ctx, u32 key, u8 ds, u32 k) { (void)ctx; (void)key; (void)ds; (void)k; return 0; }

int  omci_api_ani_exception_meter_rate_update(struct omci_ctx *ctx, u32 rate) { (void)ctx; (void)rate; return 0; }
int  omci_api_lan_frame_extra_set(struct omci_ctx *ctx, u32 lan, u32 extra) { (void)ctx; (void)lan; (void)extra; return 0; }
int  omci_api_pptp_lct_uni_update(struct omci_ctx *ctx, u16 me_id, u8 admin_state) { (void)ctx; (void)me_id; (void)admin_state; return 0; }
int  omci_api_lan_exception_setup(struct omci_ctx *ctx, u8 lport, u8 profile, u32 ing_set, u32 ing_clr, u32 eg_set, u32 eg_clr)
{ (void)ctx; (void)lport; (void)profile; (void)ing_set; (void)ing_clr; (void)eg_set; (void)eg_clr; return 0; }
/* no frame of the router's is copied to omcid */

int  omci_api_fec_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[5]) { (void)ctx; (void)me_id; (void)thr; return 0; }
int  omci_api_gal_ethernet_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0) { (void)ctx; (void)me_id; (void)thr0; return 0; }
int  omci_api_gem_port_pmhd_thr_set(struct omci_ctx *ctx, u32 gpix, u32 a, u32 b, u32 c, u32 d, u32 e)
{ (void)ctx; (void)gpix; (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
int  omci_api_gem_port_pmhd_cnt_reset(struct omci_ctx *ctx, u32 gpix) { (void)ctx; (void)gpix; return 0; }

/* ################################################################################# part 2: the core's half ######################### */
static bool mapped(struct omci_ctx *ctx, enum omci_map_type t, u32 id)
{
	u32 x;
	return omci_map_index_get(ctx, t, id, &x) == OMCI_API_SUCCESS;
}

/* ---- T-CONTs, GEM ports ---- */
int omci_api_tcont_set(struct omci_ctx *ctx, u16 me_id, u16 alloc_id)
{
	u32 x;
	(void)alloc_id;
	if (omci_qos_map_index_get(ctx, QOS_MAP_TCONT, me_id, &x) == OMCI_API_SUCCESS)
		return 0;
	for (x = 0; x < PLAN_TCONTS; x++)
		if (omci_qos_map_explicit(ctx, QOS_MAP_TCONT, me_id, x) == OMCI_API_SUCCESS)
			return 0;
	return OMCI_API_ERROR;
}
int omci_api_tcont_delete(struct omci_ctx *ctx, u16 me_id) { (void)omci_qos_map_id_remove(ctx, QOS_MAP_TCONT, me_id); return 0; }

/* the number a GEM port runs under: the map's value is the GEM port id and that number, which is the id again (it is what plat_count_get is asked
 * for). -1: no entity has the port */
static s32 gem_at(const struct omci_ctx *ctx, u16 port)
{
	const struct omci_map *m = &ctx->api.qos.gemctp;
	for (u32 i = 0; i < m->n; i++)
		if (m->idx[i] >> 16 == port)
			return (s32)(m->idx[i] & 0xffffu);
	return -1;
}

int omci_api_gem_port_network_ctp_update(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 tcont_ptr, u8 direction, u16 us_tm_ptr, u16 us_td_ptr,
					 u16 ds_pq_ptr, u16 ds_td_ptr)
{
	const struct omci_map *m = &ctx->api.qos.gemctp;
	u32 x, iwtp;
	(void)tcont_ptr; (void)direction; (void)us_tm_ptr; (void)us_td_ptr; (void)ds_pq_ptr; (void)ds_td_ptr;
	const bool there = omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, me_id, &x) == OMCI_API_SUCCESS;
	if (there && x >> 16 == gem_port_id)
		return 0;
	if (gem_at(ctx, gem_port_id) >= 0 || (!there && m->n >= PLAN_GEMS))     /* one entity for one GEM port, and a plan has room for each */
		return OMCI_API_ERROR;
	if (there) {                                            /* another number for the same entity, by a Set: what names the old one follows */
		(void)omci_qos_map_id_remove(ctx, QOS_MAP_GEMCTP, me_id);
		if (omci_map_id_get(ctx, OMCI_MAP_GEMITP_GPIX, &iwtp, x >> 16) == OMCI_API_SUCCESS) {
			(void)omci_map_id_remove(ctx, OMCI_MAP_GEMITP_GPIX, iwtp);
			(void)omci_map_explicit(ctx, OMCI_MAP_GEMITP_GPIX, iwtp, gem_port_id);
		}
	}
	return omci_qos_map_explicit(ctx, QOS_MAP_GEMCTP, me_id, (u32)gem_port_id << 16 | gem_port_id);
}

int omci_api_gem_port_network_ctp_destroy(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 us_td_ptr)
{
	(void)gem_port_id; (void)us_td_ptr;
	(void)omci_qos_map_id_remove(ctx, QOS_MAP_GEMCTP, me_id);
	return 0;
}

int omci_api_gem_interworking_tp_update(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u8 iw_option, u16 svc_profile_ptr, u16 iwtp_ptr,
					u8 gal_loopback, const struct omcid_iwtp_ports *ports)
{
	s32 g = gem_at(ctx, gem_port_id);
	(void)iw_option; (void)svc_profile_ptr; (void)iwtp_ptr; (void)gal_loopback; (void)ports;
	if (g < 0)
		return OMCI_API_ERROR;
	return mapped(ctx, OMCI_MAP_GEMITP_GPIX, me_id) ? 0 : omci_map_explicit(ctx, OMCI_MAP_GEMITP_GPIX, me_id, (u32)g);
}

/* the operational state of ME 266 / 281: 0 when the GEM port runs and, if it carries frames downstream, a bridge port takes them */
static bool gem_fed(const struct omci_ctx *ctx, u16 iwtp)
{
	struct me *m = NULL, *bp = NULL;
	while ((bp = mib_me_next(ctx->mib, 47, bp)) != NULL)
		if ((bp->data[3] == 5 || bp->data[3] == 6) && get_be16(bp->data + 4) == iwtp)
			return true;
	while ((m = mib_me_next(ctx->mib, 130, m)) != NULL)
		for (u32 i = 0; i < 8u; i++)
			if (get_be16(m->data + 2 + 2 * i) == iwtp)
				while ((bp = mib_me_next(ctx->mib, 47, bp)) != NULL)
					if (bp->data[3] == 3 && get_be16(bp->data + 4) == m->instance)
						return true;
	return false;
}
int omci_api_gem_interworking_tp_op_state_get(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u8 *state)
{
	struct me *ctp = NULL;
	while ((ctp = mib_me_next(ctx->mib, 268, ctp)) != NULL && get_be16(ctp->data) != gem_port_id)
		;
	*state = !ctp || gem_at(ctx, gem_port_id) < 0 || ((ctp->data[4] & 2u) && !gem_fed(ctx, me_id));
	return 0;
}

/* ---- bridge ports ---- */
/* the LAN port a bridge port leads to. 0 = it does · OMCI_API_NOT_FOUND = it leads to the OLT, or to no port the module has */
static int bp_lan(struct omci_ctx *ctx, u16 bp_me_id, u32 *lan)
{
	const struct me *bp = mib_me_find(ctx->mib, 47, bp_me_id);
	u16 tp = bp ? (u16)get_be16(bp->data + 4) : 0;
	switch (bp ? bp->data[3] : 0) {
	case 1:  return omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, tp, lan);
	case 4:  *lan = 4; return 0;                    /* the module's own port */
	case 7:  return omcid_uni_map_index_get(OMCID_UNI_MAP_XDSL, tp, lan);
	case 11: return omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, tp, lan);
	default: return OMCI_API_NOT_FOUND;
	}
}
/* the maps' answer to what a chip reads in its row: a LAN port, or one towards the OLT */
int omci_api_bridge_port_leads(struct omci_ctx *ctx, u32 bp, enum omci_leads *to, u32 *idx)
{
	const struct me *m = NULL;
	u32 x;
	*to = OMCI_LEADS_NOWHERE;
	while ((m = mib_me_next(ctx->mib, 47, m)) != NULL)
		if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, m->instance, &x) == OMCI_API_SUCCESS && x == bp && bp_lan(ctx, m->instance, idx) == 0)
			*to = OMCI_LEADS_LAN;
	return 0;
}

/* ---- MAC address lists: the core knows a list by the number its first address was given ---- */
static u16 mac_n[256];                                          /* (a table of ME 49 has 256 rows, and all may be in one list) */
int omci_api_mac_bridge_port_filter_table_entry_add(struct omci_ctx *ctx, u16 me_id, u32 list_in, const u8 mac[6], u32 *list_out)
{
	(void)ctx; (void)me_id; (void)mac;
	for (u32 i = 0; list_in == 0xffffffffu && i < ARRAY_LEN(mac_n); i++)
		if (!mac_n[i])
			list_in = i;
	if (list_in >= ARRAY_LEN(mac_n))
		return OMCI_API_ERROR;
	mac_n[list_in]++;
	*list_out = list_in;
	return 0;
}
int omci_api_mac_bridge_port_filter_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 list_in, const u8 mac[6], u32 *list_out)
{
	(void)ctx; (void)me_id; (void)mac;
	if (list_in >= ARRAY_LEN(mac_n) || !mac_n[list_in])
		return OMCI_API_ERROR;
	*list_out = --mac_n[list_in] ? list_in : 0xffffffffu;
	return 0;
}
int omci_api_mac_bridge_port_filter_assign(struct omci_ctx *ctx, u16 me_id, u16 bridge_me_id, u32 list_id, u8 is_sa, u8 mode)
{
	(void)list_id; (void)is_sa; (void)mode;
	return mapped(ctx, OMCI_MAP_MACBRIDGE, bridge_me_id) && mapped(ctx, OMCI_MAP_MACBRIDGEPORT, me_id) ? 0 : OMCI_API_ERROR;
}
int omci_api_mac_bridge_port_filter_preassign_table_update(struct omci_ctx *ctx, u16 me_id, const u8 f[10])
{ (void)f; return mapped(ctx, OMCI_MAP_MACBRIDGEPORT, me_id) ? 0 : OMCI_API_ERROR; }
/* the addresses learned on a port: none */
int omci_api_mac_bridge_port_bridge_table_data_bridge_table_get(struct omci_ctx *ctx, u16 me_id, u16 bridge_me_id, u8 *out, u32 cap, u32 *count)
{
	(void)out; (void)cap;
	*count = 0;
	return mapped(ctx, OMCI_MAP_MACBRIDGE, bridge_me_id) && mapped(ctx, OMCI_MAP_MACBRIDGEPORT, me_id) ? 0 : OMCI_API_ERROR;
}

/* ---- queues, traffic descriptors ---- */
int omci_api_priority_queue_create(struct omci_ctx *ctx, u16 me_id, u32 related_port, u16 sched_ptr, const struct omci_pq_params *p)
{
	u8 lan = 0, port = 0;
	(void)sched_ptr; (void)p;
	if (me_id & 0x8000u)
		return 0;
	return omci_api_uni2lan(ctx, (u16)(related_port >> 16), &lan) != 0 || plat_port_of(ctx->plat, lan, &port) != 0 ? OMCI_API_ERROR : 0;
}
/* the queue's size as the OLT reads it: the highest of its four thresholds */
int omci_api_priority_queue_alloc_size_get(struct omci_ctx *ctx, u16 me_id, const struct omci_pq_params *own, u16 *size)
{
	const struct me *q = mib_me_find(ctx->mib, 277, me_id);
	u32 v = 0;
	(void)own;
	if (!q)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < 4u; i++)
		v = MAX(v, get_be16(q->data + 26 + 2 * i));
	*size = (u16)v;
	return 0;
}

int omci_api_traffic_descriptor_update(struct omci_ctx *ctx, u16 me_id, u32 cir, u32 pir, u32 cbs, u32 pbs, u8 color_mode, u8 ingress_color_marking,
				       u8 egress_color_marking, u8 meter_type)
{
	u32 x;
	(void)color_mode; (void)ingress_color_marking; (void)egress_color_marking; (void)meter_type;
	if (plat_caps(ctx->plat)->pon == PLAT_PON_GPON && (cir > 312500000u || pir > 312500000u || cbs > 0xfffffu || pbs > 0xfffffu))    /* LIMIT: 2.5 Gbit/s, 1 MiB */
		return OMCI_API_ERROR;
	return mapped(ctx, OMCI_MAP_TRAFFDESCR, me_id) ? 0 : omci_map_id_map(ctx, OMCI_MAP_TRAFFDESCR, me_id, &x);
}
int omci_api_traffic_descriptor_destroy(struct omci_ctx *ctx, u16 me_id) { return omci_map_id_remove(ctx, OMCI_MAP_TRAFFDESCR, me_id); }

/* ---- VLAN tables: what a chip answers of them ---- */
#define LANS 8u
static struct { u32 key; bool way[2]; } ev[OMCID_EV_INST_MAX];                 /* key 0: free. LIMIT: 16 tables */
static bool lan_down[LANS];                                                    /* the table that runs there has rules for the frames towards the router */
static struct { u16 me; bool way[2]; } lan_mc[LANS];                           /* the tags of the multicast frames on that port */

void omci_vlan_api_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	memset(ev, 0, sizeof ev);
	memset(lan_down, 0, sizeof lan_down);
}

static s32 ev_at(u32 key, bool make)
{
	s32 free_i = -1;
	for (u32 i = 0; i < ARRAY_LEN(ev); i++) {
		if (ev[i].key == key)
			return (s32)i;
		if (!ev[i].key && free_i < 0)
			free_i = (s32)i;
	}
	if (make && free_i >= 0)
		ev[free_i].key = key;
	return make ? free_i : -1;
}

int omci_api_vlan_table_set(struct omci_ctx *ctx, u32 key, bool down, u16 in_tpid, u16 out_tpid, const u8 dscp_map[24])
{
	s32 i = ev_at(key, true);
	(void)ctx; (void)in_tpid; (void)out_tpid; (void)dscp_map;
	if (i < 0)
		return OMCI_API_NOT_FOUND;
	ev[i].way[0] = true;
	ev[i].way[1] |= down;
	return 0;
}
int omci_api_vlan_tags_set(struct omci_ctx *ctx, u32 key, u8 us_mode, u16 us_tci, u8 ds_mode)
{
	s32 i = us_mode || ds_mode ? ev_at(key, true) : 0;
	(void)ctx; (void)us_tci;
	if (i < 0)
		return OMCI_API_ERROR;
	if (us_mode)
		ev[i].way[0] = true;
	if (ds_mode)
		ev[i].way[1] = true;
	return 0;
}
/* the tables it was given and did not have taken from it */
bool omci_api_vlan_table_there(u32 key)
{
	s32 i = ev_at(key, false);
	return i >= 0 && (ev[i].way[0] || ev[i].way[1]);
}
int omci_api_vlan_table_drop(struct omci_ctx *ctx, u32 key)
{
	s32 i = ev_at(key, false);
	(void)ctx;
	if (i >= 0)
		memset(&ev[i], 0, sizeof ev[i]);
	return 0;
}

int omci_api_lan_port_plain_egress_on(struct omci_ctx *ctx, u16 lan) { (void)ctx; return lan < LANS && lan_down[lan]; }
int omci_api_vlan_lan(struct omci_ctx *ctx, u32 lan, u32 key, bool up, bool down)
{
	(void)ctx; (void)key; (void)up;
	if (lan < LANS)
		lan_down[lan] = down;
	return 0;
}

/* ---- multicast ---- */
void omci_api_mcast_reset(void) { omci_mcast_map22_reset(); memset(lan_mc, 0, sizeof lan_mc); }

int omci_api_mcast_ext_vlan_set(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 us_ctrl, u16 us_tci, u8 ds_ctrl, u16 ds_tci)
{
	(void)ctx; (void)us_tci; (void)ds_tci;
	if (ds_ctrl >= 8 || (us_ctrl >= 4 && us_ctrl != OMCID_MC_US_STRIP))
		return OMCI_API_ERROR;                  /* a tag control nobody defines */
	if (lan < LANS) {
		lan_mc[lan].me = me_id;
		lan_mc[lan].way[0] = us_ctrl != 0;
		lan_mc[lan].way[1] = ds_ctrl != 0;
	}
	return 0;
}
int omci_api_mcast_ext_vlan_clear(struct omci_ctx *ctx, u16 me_id, u16 lan)
{
	(void)ctx; (void)me_id;
	if (lan < LANS)
		memset(&lan_mc[lan], 0, sizeof lan_mc[lan]);
	return 0;
}
/* 1: the port has what these controls ask for */
int omci_api_mcast_ext_vlan_check(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 us_ctrl, u8 ds_ctrl)
{
	(void)ctx;
	return lan < LANS && lan_mc[lan].way[0] == (us_ctrl != 0) && lan_mc[lan].way[1] == (ds_ctrl != 0) &&
	       ((!us_ctrl && !ds_ctrl) || lan_mc[lan].me == me_id);
}
int omci_api_mcast_zte_ext_vlan_set(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 ctrl, u8 n, const u8 *rows)
{
	(void)ctx; (void)rows;
	if ((ctrl == 1 || ctrl == 2) && n >= 7u)
		return OMCI_API_ERROR;
	if (lan < LANS) {
		lan_mc[lan].me = me_id;
		lan_mc[lan].way[1] = ctrl == 1 || ctrl == 2;
	}
	return 0;
}
int omci_api_mcast_zte_ext_vlan_clear(struct omci_ctx *ctx, u16 me_id, u16 lan)
{ (void)ctx; (void)me_id; if (lan < LANS) lan_mc[lan].way[1] = false; return 0; }

/* ---- the module's own page port (ME 83) ---- */
int omci_api_pptp_lct_uni_create(struct omci_ctx *ctx, u16 me_id)
{
	u8 lan = 0;
	int rc = omci_api_uni2lan(ctx, me_id, &lan);
	return rc != 0 ? rc : omcid_uni_map_explicit(OMCID_UNI_MAP_LCT, me_id, lan);
}
int omci_api_pptp_lct_uni_destroy(struct omci_ctx *ctx, u16 me_id) { (void)ctx; return omcid_uni_map_id_remove(OMCID_UNI_MAP_LCT, me_id); }

/* ---- counters of what is not a port of the chip: nothing is counted, but whether the entity runs is told ---- */
int omci_pm_bp_lan_get(struct omci_ctx *ctx, u16 bp_me_id, u8 *lan)
{
	u32 l = 0;
	int rc = mapped(ctx, OMCI_MAP_MACBRIDGEPORT, bp_me_id) ? bp_lan(ctx, bp_me_id, &l) : 1;
	*lan = (u8)l;
	return rc;
}
static int pm_uni(struct omci_ctx *ctx, u16 me_id) { return mapped(ctx, OMCI_MAP_PPTPETHUNI, me_id) ? 0 : OMCI_API_NOT_FOUND; }
static int pm_bp(struct omci_ctx *ctx, u16 me_id) { u8 lan; int rc = omci_pm_bp_lan_get(ctx, me_id, &lan); return rc == OMCI_API_NOT_FOUND ? 0 : rc; }
int omci_api_ethernet_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[14]) { (void)thr; return pm_uni(ctx, me_id); }
int omci_api_ethernet_pmhd2_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0) { (void)thr0; return pm_uni(ctx, me_id); }
int omci_api_ethernet_pmhd3_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[4]) { (void)thr; return pm_uni(ctx, me_id); }
int omci_api_ethernet_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id) { return pm_uni(ctx, me_id); }
int omci_api_ethernet_us_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[4]) { u8 lan; (void)thr; return omci_pm_bp_lan_get(ctx, me_id, &lan); }
int omci_api_ethernet_us_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id) { return pm_bp(ctx, me_id); }
int omci_api_ethernet_ds_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id) { return pm_bp(ctx, me_id); }
int omci_api_mac_bridge_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0) { (void)thr0; return mapped(ctx, OMCI_MAP_MACBRIDGE, me_id) ? 0 : OMCI_API_ERROR; }
int omci_api_mac_bridge_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool reset, bool curr, u32 *learn_discard)
{ (void)reset; (void)curr; *learn_discard = 0; return mapped(ctx, OMCI_MAP_MACBRIDGE, me_id) ? 0 : OMCI_API_ERROR; }
int omci_api_mac_bridge_port_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *fwd, u64 *delay, u64 *recv, u64 *recv_discard)
{ (void)curr; (void)reset; *fwd = *delay = *recv = *recv_discard = 0; return mapped(ctx, OMCI_MAP_MACBRIDGEPORT, me_id) ? 0 : OMCI_API_ERROR; }
int omci_api_mac_bridge_port_total_get(struct omci_ctx *ctx, u16 me_id, u64 *in_good, u64 *in_discard)
{ *in_good = *in_discard = 0; return mapped(ctx, OMCI_MAP_MACBRIDGEPORT, me_id) ? 0 : OMCI_API_ERROR; }

/* ---- ME 334 and 425: a router port and a GEM port have counters. out: dropped, bytes, frames, broadcast, multicast, bad check value, too short, too
 * long, then the frames by their length */
#define SIX(i) (i), (i) + 1, (i) + 2, (i) + 3, (i) + 4, (i) + 5
static int ext_port(struct omci_ctx *ctx, int found, u32 lan, bool up, u64 out[14])
{
	static const u8 rx[14] = { PLAT_PORT_RX_NO_BUFFER, PLAT_PORT_RX_BYTES, PLAT_PORT_RX_FRAMES, PLAT_PORT_RX_BC, PLAT_PORT_RX_MC, PLAT_PORT_RX_CRC,
				   PLAT_PORT_RX_SHORT, PLAT_PORT_RX_LONG, SIX(PLAT_PORT_RX_64) };
	static const u8 tx[14] = { PLAT_PORT_TX_DROPPED, PLAT_PORT_TX_BYTES, PLAT_PORT_TX_FRAMES, PLAT_PORT_TX_BC, PLAT_PORT_TX_MC, PLAT_PORT_N,
				   PLAT_PORT_N, PLAT_PORT_TX_LONG, SIX(PLAT_PORT_TX_64) };
	u64 v[PLAT_PORT_N + 1];
	if (found != 0 || plat_count_get(ctx->plat, PLAT_CT_PORT, lan, PLAT_SPAN_TOTAL, v) != PLAT_OK)
		return OMCI_API_ERROR;
	v[PLAT_PORT_N] = 0;                             /* nothing leaves too short, or damaged */
	for (u32 i = 0; i < 14u; i++)
		out[i] = v[(up ? rx : tx)[i]];
	return 0;
}
#undef SIX
static int ext_gem(struct omci_ctx *ctx, int found, u32 gem, bool up, u64 out[14])
{
	u64 v[PLAT_GEM_N];
	if (found != 0 || plat_count_get(ctx->plat, PLAT_CT_GEM, gem, PLAT_SPAN_TOTAL, v) != PLAT_OK)
		return OMCI_API_ERROR;
	out[0] = up ? 0 : v[PLAT_GEM_LOST];
	out[1] = v[up ? PLAT_GEM_TX_BYTES : PLAT_GEM_RX_BYTES];
	out[2] = v[up ? PLAT_GEM_TX_FRAMES : PLAT_GEM_RX_FRAMES];
	return 0;
}
int omci_api_eth_ext_pmhd_total_cnt_get(struct omci_ctx *ctx, u16 parent_class, u16 parent_me, u8 dir, u64 out[14])
{
	const bool up = dir == 1u;
	u32 x = 0;
	int rc;
	memset(out, 0, 14u * sizeof out[0]);
	switch (parent_class) {
	case 11:  rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, parent_me, &x); return ext_port(ctx, rc, x, up, out);
	case 329: rc = omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, parent_me, &x);  return ext_port(ctx, rc, x, up, out);
	case 46:  return mapped(ctx, OMCI_MAP_MACBRIDGE, parent_me) ? 0 : OMCI_API_ERROR;
	case 47:
		if (!mapped(ctx, OMCI_MAP_MACBRIDGEPORT, parent_me))
			return OMCI_API_ERROR;
		rc = bp_lan(ctx, parent_me, &x);
		return rc == OMCI_API_NOT_FOUND ? 0 : ext_port(ctx, rc, x, up, out);
	case 263: return 0;
	case 266: rc = omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, parent_me, &x); return ext_gem(ctx, rc, x, up, out);
	case 281:
		if (up)
			return 0;
		rc = omci_mcast_map22_get(parent_me, &x);
		if (rc == 0)
			rc = omci_pm_gemctp_gpix(ctx, (u16)x, &x);
		return ext_gem(ctx, rc, x, false, out);
	default:  return -3;
	}
}
