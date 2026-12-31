/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_map.c — which number an entity runs under: the id -> index maps every handler group and the platform's side of the forwarding
 * share, and the answers that come from them alone. Nothing here asks the chip */
#include "omcid.h"
#include "omcid_mcast.h"
#include "omcid_overlay.h"
#include "omcid_pm.h"
#include "omcid_qos.h"
#include "omcid_uni.h"
#include "base/base.h"
#include <string.h>

/* ================================================================================================ the mapper == */
static struct omci_map *map_of(struct omci_ctx *ctx, enum omci_map_type t)
{
	if (!ctx || (u32)t >= OMCI_MAP_TYPES)
		return NULL;
	return &ctx->api.map[t];
}

/* how many indices a map has, from 0; a platform that says 0 of a thing has none of it */
static u32 map_size(const struct omci_ctx *ctx, enum omci_map_type t)
{
	switch (t) {
	case OMCI_MAP_MACBRIDGE:     return MIN(plat_caps(ctx->plat)->bridges, ARRAY_LEN(ctx->api.bridge));
	case OMCI_MAP_MACBRIDGEPORT: return plat_caps(ctx->plat)->bridge_ports;
	case OMCI_MAP_DOT1PMAPPER:   return plat_caps(ctx->plat)->mappers;
	case OMCI_MAP_TRAFFDESCR:    return 0x21u;
	default:                     return 0x10000u;
	}
}

static int map_find_id(const struct omci_map *m, u32 id)
{
	for (u32 i = 0; i < m->n; i++)
		if (m->id[i] == id)
			return (int)i;
	return -1;
}

static int map_find_idx(const struct omci_map *m, u32 idx)
{
	for (u32 i = 0; i < m->n; i++)
		if (m->idx[i] == idx)
			return (int)i;
	return -1;
}

static int map_add(struct omci_map *m, u32 id, u32 idx)
{
	if (m->n >= OMCID_MAP_CAP)
		return OMCI_API_ERROR;
	m->id[m->n] = id;
	m->idx[m->n] = idx;
	m->n++;
	return OMCI_API_SUCCESS;
}

static void map_drop(struct omci_map *m, u32 pos)
{
	m->n--;
	m->id[pos] = m->id[m->n];
	m->idx[pos] = m->idx[m->n];
}

int omci_map_index_get(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 *idx)
{
	struct omci_map *m = map_of(ctx, t);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;   /* DATA: 4.5.0 index_get "is not found" -> OMCI_API_NOT_FOUND */
	*idx = m->idx[pos];
	return OMCI_API_SUCCESS;
}

int omci_map_id_get(struct omci_ctx *ctx, enum omci_map_type t, u32 *id, u32 idx)
{
	struct omci_map *m = map_of(ctx, t);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_idx(m, idx);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	*id = m->id[pos];
	return OMCI_API_SUCCESS;
}

/* DATA (4.5.0 id_map + free_key_find): an id already mapped is an error; the index is the LOWEST free one. */
int omci_map_id_map(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 *idx)
{
	struct omci_map *m = map_of(ctx, t);
	u32 size;
	if (!m || map_find_id(m, id) >= 0)
		return OMCI_API_ERROR;
	size = map_size(ctx, t);
	for (u32 v = 0; v < size; v++)
		if (map_find_idx(m, v) < 0) {
			if (map_add(m, id, v) != OMCI_API_SUCCESS)
				return OMCI_API_ERROR;
			*idx = v;
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_ERROR;           /* no free index (4.5.0 "No free key") */
}

/* DATA (4.5.0 explicit_map): both keys must be free and the index in range. */
int omci_map_explicit(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 idx)
{
	struct omci_map *m = map_of(ctx, t);
	if (!m || idx >= map_size(ctx, t) || map_find_id(m, id) >= 0 || map_find_idx(m, idx) >= 0)
		return OMCI_API_ERROR;
	return map_add(m, id, idx);
}

int omci_map_id_remove(struct omci_ctx *ctx, enum omci_map_type t, u32 id)
{
	struct omci_map *m = map_of(ctx, t);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	map_drop(m, (u32)pos);
	return OMCI_API_SUCCESS;
}

int omci_map_index_remove(struct omci_ctx *ctx, enum omci_map_type t, u32 idx)
{
	struct omci_map *m = map_of(ctx, t);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_idx(m, idx);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	map_drop(m, (u32)pos);
	return OMCI_API_SUCCESS;
}

void omci_api_mapper_reset(struct omci_ctx *ctx)
{
	if (ctx)
		memset(&ctx->api, 0, sizeof ctx->api);
}

/* ================================================================================== the group's maps ======== */
static struct omci_map *qmap(struct omci_ctx *ctx, enum omci_qos_map t, u32 *max)
{
	struct omci_qos_state *q;
	*max = 0;
	if (!ctx)
		return NULL;   /* no omci ctx (no api state): every map operation fails cleanly */
	q = &ctx->api.qos;
	switch (t) {
	case QOS_MAP_TCONT:    *max = MAX(plat_caps(ctx->plat)->tconts, 32u) - 1u; return &q->tcont;     /* type 0:  idx 0..0x1f; more where the chip has more */
	case QOS_MAP_GEMCTP:   *max = 0xffffffffu;  return &q->gemctp;    /* type 19: idx 0..0xffffffff */
	case QOS_MAP_DS_METER: *max = 0xffffu;      return &q->ds_meter;  /* type 20: idx 0..0xffff */
	case QOS_MAP_US_METER: *max = 0xffffu;      return &q->us_meter;  /* type 21: idx 0..0xffff */
	case QOS_MAP_PQ_TBS:   *max = 0xffu;        return &q->pq_tbs;    /* type 48: idx 0..0xff */
	}
	*max = 0;
	return NULL;
}

int omci_qos_map_index_get(struct omci_ctx *ctx, enum omci_qos_map t, u32 id, u32 *idx)
{
	u32 max;
	struct omci_map *m = qmap(ctx, t, &max);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	*idx = m->idx[pos];
	return OMCI_API_SUCCESS;
}

int omci_qos_map_explicit(struct omci_ctx *ctx, enum omci_qos_map t, u32 id, u32 idx)
{
	u32 max;
	struct omci_map *m = qmap(ctx, t, &max);
	if (!m || idx > max || map_find_id(m, id) >= 0 || map_find_idx(m, idx) >= 0 || m->n >= OMCID_MAP_CAP)
		return OMCI_API_ERROR;
	m->id[m->n] = id;
	m->idx[m->n] = idx;
	m->n++;
	return OMCI_API_SUCCESS;
}

int omci_qos_map_id_remove(struct omci_ctx *ctx, enum omci_qos_map t, u32 id)
{
	u32 max;
	struct omci_map *m = qmap(ctx, t, &max);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	m->n--;
	m->id[pos] = m->id[m->n];
	m->idx[pos] = m->idx[m->n];
	return OMCI_API_SUCCESS;
}

/* ==================================================================================== the private maps == */
static struct omci_map g_map[OMCID_UNI_MAPS];

int omcid_uni_map_index_get(enum omcid_uni_map t, u32 id, u32 *idx)
{
	int pos;
	if ((u32)t >= OMCID_UNI_MAPS)
		return OMCI_API_ERROR;
	pos = map_find_id(&g_map[t], id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	*idx = g_map[t].idx[pos];
	return OMCI_API_SUCCESS;
}

/* DATA shape (4.5.0 explicit_map, as omci_map_explicit): both keys free, else an error. */
int omcid_uni_map_explicit(enum omcid_uni_map t, u32 id, u32 idx)
{
	struct omci_map *m;
	if ((u32)t >= OMCID_UNI_MAPS)
		return OMCI_API_ERROR;
	m = &g_map[t];
	if (map_find_id(m, id) >= 0 || m->n >= OMCID_MAP_CAP)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < m->n; i++)
		if (m->idx[i] == idx)
			return OMCI_API_ERROR;
	m->id[m->n] = id;
	m->idx[m->n] = idx;
	m->n++;
	return OMCI_API_SUCCESS;
}

int omcid_uni_map_id_remove(enum omcid_uni_map t, u32 id)
{
	struct omci_map *m;
	int pos;
	if ((u32)t >= OMCID_UNI_MAPS)
		return OMCI_API_ERROR;
	m = &g_map[t];
	pos = map_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	m->n--;
	m->id[pos] = m->id[m->n];
	m->idx[pos] = m->idx[m->n];
	return OMCI_API_SUCCESS;
}

/* MIB build / MIB reset (4.5.0 omci_api_mapper_reset empties every map). The portmap is init-time capability: kept. */
void omcid_uni_api_reset(void)
{
	memset(g_map, 0, sizeof g_map);
}

#define MAP22_CAP 256u
static struct { u32 n; u16 id[MAP22_CAP]; u16 ctp[MAP22_CAP]; } map22;

int omci_mcast_map22_get(u16 mc_iwtp_me_id, u32 *ctp_me_id)
{
	for (u32 i = 0; i < map22.n; i++)
		if (map22.id[i] == mc_iwtp_me_id) {
			*ctp_me_id = map22.ctp[i];
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_NOT_FOUND;
}

static int map22_explicit(u16 id, u16 ctp)
{
	for (u32 i = 0; i < map22.n; i++)
		if (map22.id[i] == id || map22.ctp[i] == ctp)
			return OMCI_API_ERROR;   /* 4.5.0 explicit_map: both keys must be free */
	if (map22.n >= MAP22_CAP)
		return OMCI_API_ERROR;
	map22.id[map22.n] = id;
	map22.ctp[map22.n] = ctp;
	map22.n++;
	return OMCI_API_SUCCESS;
}

static int map22_remove(u16 id)
{
	for (u32 i = 0; i < map22.n; i++)
		if (map22.id[i] == id) {
			map22.n--;
			map22.id[i] = map22.id[map22.n];
			map22.ctp[i] = map22.ctp[map22.n];
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_NOT_FOUND;
}

/* map 22 back to empty (process start, a MIB build, tests) */
void omci_mcast_map22_reset(void) { memset(&map22, 0, sizeof map22); }

/* ==================================================================== what stands in a map and nowhere else ==== */
int omci_api_uni2lan(struct omci_ctx *ctx, u16 uni_me_id, u8 *lport)
{
	(void)ctx;
	if (!(uni_me_id & 0xffu))
		return OMCI_API_ERROR;
	*lport = (u8)(uni_me_id - 1u);
	return OMCI_API_SUCCESS;
}

/* ================================================================================================= VEIP == */
int omci_api_veip_create(struct omci_ctx *ctx, u16 me_id)
{
	u8 lan;
	int rc = omci_api_uni2lan(ctx, me_id, &lan);
	(void)ctx;
	if (rc != 0)
		return rc;
	return omcid_uni_map_explicit(OMCID_UNI_MAP_VEIP, me_id, lan);
}

int omci_api_veip_destroy(struct omci_ctx *ctx, u16 me_id)
{
	(void)ctx;
	return omcid_uni_map_id_remove(OMCID_UNI_MAP_VEIP, me_id);
}

/* ========================================================================== T-CONT (262), GEM interworking TP (266) == */
int omci_api_tcont_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 idx;
	if (ctx && omci_qos_map_index_get(ctx, QOS_MAP_TCONT, me_id, &idx) == OMCI_API_SUCCESS)
		(void)omci_qos_map_id_remove(ctx, QOS_MAP_TCONT, me_id);
	return 0;
}

/* DATA (4.5.0 omci_api_gem_interworking_tp_destroy l.145-168): mapper-only cleanup, no ioctl — drop the GEMITP->GPIX
 * binding if there is one. */
int omci_api_gem_interworking_tp_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 tmp;
	if (!ctx || omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, me_id, &tmp) != OMCI_API_SUCCESS)
		return 0;
	return omci_map_id_remove(ctx, OMCI_MAP_GEMITP_GPIX, me_id);
}

/* ============================================================================ the VLAN table of a LAN port ======== */
/* two notes about one port. HELD: the table (its key) whose entity names the port, one for each: a second one is refused. RUNS: the one the port's
 * row names, so the last one written is the one its frames meet — a table on a UNI's bridge port writes the row and never holds the port */
static struct omci_map g_ev_held;
static u32 g_ev_runs[OMCID_EV_LANS];

void omcid_ev_lan_reset(void)
{
	memset(&g_ev_held, 0, sizeof g_ev_held);
	memset(g_ev_runs, 0, sizeof g_ev_runs);
}

bool omcid_ev_lan_held(u32 lan, u32 *key)
{
	const int i = map_find_idx(&g_ev_held, lan);
	if (i >= 0 && key)
		*key = g_ev_held.id[i];
	return i >= 0;
}

bool omcid_ev_lan_of(u32 key, u32 *lan)
{
	const int i = map_find_id(&g_ev_held, key);
	if (i >= 0)
		*lan = g_ev_held.idx[i];
	return i >= 0;
}

int omcid_ev_lan_hold(u32 key, u32 lan)
{
	return map_find_id(&g_ev_held, key) >= 0 || map_find_idx(&g_ev_held, lan) >= 0 ? OMCI_API_ERROR : map_add(&g_ev_held, key, lan);
}

void omcid_ev_lan_free(u32 key)
{
	const int i = map_find_id(&g_ev_held, key);
	if (i >= 0)
		map_drop(&g_ev_held, (u32)i);
}

u32  omcid_ev_lan_runs(u32 lan) { return lan < OMCID_EV_LANS ? g_ev_runs[lan] : 0u; }
void omcid_ev_lan_ran(u32 lan, u32 key)
{
	if (lan < OMCID_EV_LANS)
		g_ev_runs[lan] = key;
}

/* ===================================================================== 281 Multicast GEM interworking TP ======== */
int omci_api_multicast_gem_interworking_tp_update(struct omci_ctx *ctx, u16 me_id, u16 ctp_ptr)
{
	u32 cur;
	(void)ctx;
	if (omci_mcast_map22_get(me_id, &cur) == OMCI_API_SUCCESS) {
		if (cur == ctp_ptr)
			return OMCI_API_SUCCESS;
		(void)map22_remove(me_id);
	}
	return map22_explicit(me_id, ctp_ptr);
}

int omci_api_multicast_gem_interworking_tp_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 cur;
	(void)ctx;
	if (omci_mcast_map22_get(me_id, &cur) != OMCI_API_SUCCESS)
		return OMCI_API_SUCCESS;
	return map22_remove(me_id);
}

int omci_api_multicast_gem_interworking_tp_mc_addr_add(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 sec_idx,
						       u32 start, u32 stop)
{
	(void)ctx; (void)me_id; (void)gem_port_id; (void)sec_idx; (void)start; (void)stop;
	return OMCI_API_SUCCESS;
}

int omci_api_multicast_gem_interworking_tp_mc_addr_remove(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 sec_idx)
{
	(void)ctx; (void)me_id; (void)gem_port_id; (void)sec_idx;
	return OMCI_API_SUCCESS;
}

int omci_pm_gemctp_gpix(struct omci_ctx *ctx, u16 ctp_me_id, u32 *gpix)
{
	u32 v;
	int rc = omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, ctp_me_id, &v);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	*gpix = v & 0xffffu;
	return OMCI_API_SUCCESS;
}

/* ============================================================================================ all of them ==== */
void omci_api_maps_visit(struct omci_ctx *ctx, omci_map_visit_fn fn, void *user)
{
	static const u32 central[OMCI_MAP_TYPES] = { 10, 1, 16, 42, 27, 24, 13, 14 };
	static const u32 qtype[5] = { 0, 19, 20, 21, 48 };                              /* omcid.h struct omci_qos_state */
	const struct omci_map *qos[5];
	if (!ctx || !fn)
		return;
	for (u32 t = 0; t < OMCI_MAP_TYPES; t++)
		for (u32 i = 0; i < ctx->api.map[t].n; i++)
			fn(user, central[t], ctx->api.map[t].id[i], ctx->api.map[t].idx[i]);
	qos[0] = &ctx->api.qos.tcont;
	qos[1] = &ctx->api.qos.gemctp;
	qos[2] = &ctx->api.qos.ds_meter;
	qos[3] = &ctx->api.qos.us_meter;
	qos[4] = &ctx->api.qos.pq_tbs;
	for (u32 t = 0; t < 5; t++)
		for (u32 i = 0; i < qos[t]->n; i++)
			fn(user, qtype[t], qos[t]->id[i], qos[t]->idx[i]);
}

void omcid_uni_maps_visit(omci_map_visit_fn fn, void *user)
{
	static const u32 stype[OMCID_UNI_MAPS] = { 28, 30, 31, 29 };   /* LCT, VEIP, xDSL, LCT meter */
	if (!fn)
		return;
	for (u32 t = 0; t < OMCID_UNI_MAPS; t++)
		for (u32 i = 0; i < g_map[t].n; i++)
			fn(user, stype[t], g_map[t].id[i], g_map[t].idx[i]);
}

void omci_mcast_maps_visit(omci_map_visit_fn fn, void *user)
{
	if (!fn)
		return;
	for (u32 i = 0; i < map22.n; i++)
		fn(user, 22, map22.id[i], map22.ctp[i]);
}
