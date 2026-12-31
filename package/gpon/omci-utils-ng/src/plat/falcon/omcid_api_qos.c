/* SPDX-License-Identifier: GPL-2.0-only */
#include "plat/falcon/falcon.h"
#include "omcid_qos.h"
#include "omcid_equip.h"   /* omcid_onu_g_traff_mgmt_latched: the option the module runs */
#include "base/base.h"
#include <string.h>


static int tbs_id_map(struct omci_ctx *ctx, u32 id, u32 *idx)
{
	for (u32 v = 0; v <= 0xffu; v++)
		if (!(v >= OMCID_TBS_DRIVER_FIRST && v <= OMCID_TBS_DRIVER_LAST) && omci_qos_map_explicit(ctx, QOS_MAP_PQ_TBS, id, v) == OMCI_API_SUCCESS) {
			*idx = v;
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_ERROR;   /* the id has one, or none is free */
}

/* =================================================================================== traffic descriptor ===== */
static struct omci_qos_td *td_at(struct omci_ctx *ctx, u32 idx)
{
	return ctx && idx < OMCID_QOS_TD_MAX ? &ctx->api.qos.td[idx] : NULL;
}

int omci_api_traffic_descriptor_get(struct omci_ctx *ctx, u32 td_idx, struct omci_qos_td *out)
{
	struct omci_qos_td *t = td_at(ctx, td_idx);
	if (!t)
		return OMCI_API_ERROR;
	memcpy(out, t, sizeof *out);
	return OMCI_API_SUCCESS;
}

int omci_api_traffic_descriptor_meter_attach(struct omci_ctx *ctx, u32 td_idx, u8 meter_idx)
{
	struct omci_qos_td *t = td_at(ctx, td_idx);
	if (!t)
		return OMCI_API_ERROR;
	(void)omci_api_traffic_descriptor_meter_detach(ctx, meter_idx);
	for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
		if (!t->meter_en[i]) {
			t->meter_idx[i] = meter_idx;
			t->meter_en[i] = 1;
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_ERROR;
}

int omci_api_traffic_descriptor_meter_detach(struct omci_ctx *ctx, u8 meter_idx)
{
	if (!ctx)
		return OMCI_API_ERROR;
	for (u32 k = 0; k < OMCID_QOS_TD_MAX; k++) {
		struct omci_qos_td *t = &ctx->api.qos.td[k];
		if (!t->valid)
			continue;
		for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
			if (t->meter_en[i] == 1 && t->meter_idx[i] == meter_idx) {
				t->meter_en[i] = 0;
				t->meter_idx[i] = 0xff;
				break;
			}
	}
	return OMCI_API_SUCCESS;
}

int omci_api_traffic_descriptor_shaper_attach(struct omci_ctx *ctx, u32 td_idx, u8 shaper_idx)
{
	struct omci_qos_td *t = td_at(ctx, td_idx);
	if (!t)
		return OMCI_API_ERROR;
	for (u32 k = 0; k < OMCID_QOS_TD_MAX; k++) {
		struct omci_qos_td *o = &ctx->api.qos.td[k];
		if (!o->valid)
			continue;
		for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
			if (o->shaper_en[i] == 1 && o->shaper_idx[i] == shaper_idx) {
				o->shaper_en[i] = 0;
				o->shaper_idx[i] = 0xff;
				break;
			}
	}
	for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
		if (!t->shaper_en[i]) {
			t->shaper_idx[i] = shaper_idx;
			t->shaper_en[i] = 1;
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_ERROR;
}

int omci_api_traffic_descriptor_shaper_detach(struct omci_ctx *ctx, u32 td_idx)
{
	struct omci_qos_td *t = td_at(ctx, td_idx);
	if (t)
		for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
			t->shaper_en[i] = 0;
	return OMCI_API_ERROR;
}

int omci_api_shaper_set(struct omci_ctx *ctx, u32 td_idx, u32 shaper_idx)
{
	struct gpe_token_bucket_shaper_cfg s;
	struct omci_qos_td *t = td_at(ctx, td_idx);
	if (!t)
		return OMCI_API_ERROR;
	memset(&s, 0, sizeof s);
	s.index = shaper_idx;
	s.enable = 1;
	s.mode = t->meter_type;
	s.cir = t->cir;
	s.pir = t->pir;
	s.cbs = t->cbs;
	s.pbs = t->pbs;
	return omci_api_issue(ctx, OMCID_IOC_GPE_TBS_CFG_SET, &s, sizeof s);
}

int omci_api_shaper_clean(struct omci_ctx *ctx, u32 td_idx)
{
	struct gpe_token_bucket_shaper_cfg s;
	struct omci_qos_td *t = td_at(ctx, td_idx);
	if (!t)
		return OMCI_API_SUCCESS;
	for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++) {
		if (!t->shaper_en[i])
			continue;
		memset(&s, 0, sizeof s);
		s.index = t->shaper_idx[i];
		s.cir = s.pir = OMCID_TBS_CLEAN_RATE;
		s.cbs = s.pbs = OMCID_TBS_CLEAN_BURST;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_TBS_CFG_SET, &s, sizeof s);
	}
	return OMCI_API_SUCCESS;
}

int omci_api_meter_create(struct omci_ctx *ctx, u32 *meter_idx)
{
	u32 m = 0;   /* gpe_meter {index} (4 B, _IOR) */
	int rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CREATE, &m, sizeof m);
	*meter_idx = m;
	return rc;
}

int omci_api_meter_delete(struct omci_ctx *ctx, u8 meter_idx)
{
	u32 m = meter_idx;
	return omci_api_issue(ctx, OMCID_IOC_GPE_METER_DELETE, &m, sizeof m);
}

int omci_api_meter_set(struct omci_ctx *ctx, u16 meter_idx, const struct omci_qos_td *td)
{
	struct gpe_meter_cfg m;
	memset(&m, 0, sizeof m);
	m.index = meter_idx;
	m.cir = td->cir;
	m.pir = td->pir;
	m.cbs = td->cbs;
	m.pbs = td->pbs;
	m.color_aware = td->color_mode;
	m.mode = td->meter_type;
	return omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, sizeof m);
}

int omci_api_traffic_descriptor_update(struct omci_ctx *ctx, u16 me_id, u32 cir, u32 pir, u32 cbs, u32 pbs,
				       u8 color_mode, u8 ingress_color_marking, u8 egress_color_marking, u8 meter_type)
{
	u32 idx = 0;
	struct omci_qos_td *t;
	int rc;
	(void)ingress_color_marking; (void)egress_color_marking;
	if (pbs > OMCID_TD_BURST_MAX || cbs > OMCID_TD_BURST_MAX || pir > OMCID_TD_RATE_MAX || cir > OMCID_TD_RATE_MAX)
		return OMCI_API_ERROR;
	rc = omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, me_id, &idx);
	if (rc == OMCI_API_NOT_FOUND) {
		if (omci_map_id_map(ctx, OMCI_MAP_TRAFFDESCR, me_id, &idx) != OMCI_API_SUCCESS)
			return OMCI_API_ERROR;
	} else if (rc != OMCI_API_SUCCESS) {
		return OMCI_API_ERROR;
	}
	t = td_at(ctx, idx);
	if (!t)
		return OMCI_API_ERROR;   /* "Not enough Traffic Descriptor buffer available" */
	t->cir = cir;
	t->pir = pir;
	t->cbs = cbs;
	t->pbs = pbs;
	t->color_mode = color_mode;
	t->meter_type = meter_type;
	t->valid = 1;
	for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
		if (t->shaper_en[i] == 1 && omci_api_shaper_set(ctx, idx, t->shaper_idx[i]) != 0)
			return OMCI_API_ERROR;   /* "Failed to update shaper index=%d" */
	for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
		if (t->meter_en[i] == 1 && omci_api_meter_set(ctx, t->meter_idx[i], t) != 0)
			return OMCI_API_ERROR;   /* "Failed to update meter index=%d" */
	return OMCI_API_SUCCESS;
}

int omci_api_traffic_descriptor_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 idx = 0;
	struct omci_qos_td *t;
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, me_id, &idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	rc = omci_api_shaper_clean(ctx, idx);
	if (rc != 0)
		return rc;
	t = td_at(ctx, idx);
	if (t) {
		for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++) {
			t->shaper_en[i] = 0;
			t->meter_en[i] = 0;
		}
		t->valid = 0;
	}
	if (omci_map_index_remove(ctx, OMCI_MAP_TRAFFDESCR, idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	return OMCI_API_SUCCESS;
}

/* ==================================================================================== traffic scheduler ===== */
int omci_api_traffic_scheduler_create(struct omci_ctx *ctx, u16 me_id, u16 tcont_ptr, u16 sched_ptr, u8 policy,
				      u8 priority_weight)
{
	struct gpe_sched_create c, conn;
	u32 sched_index = me_id & 0xffu, epn = tcont_ptr & 0xffu, tbs = 0;
	bool ani = false;
	int rc;
	memset(&c, 0, sizeof c);
	c.index = sched_index;
	c.scheduler_id = me_id;
	c.scheduler_policy = policy;
	c.priority_weight = priority_weight;
	if ((u16)(sched_ptr - 1u) < 0xfffeu) {
		c.connected_scheduler_index = sched_ptr & 0xffu;
	} else if ((u16)(tcont_ptr - 1u) < 0xfffeu) {
		c.connected_scheduler_index = OMCID_SCHED_INDEX_TCONT + epn;
		ani = true;
	} else {
		c.use_regular = 1;
		c.port_idx = sched_index;
	}
	if (!c.use_regular) {
		memset(&conn, 0, sizeof conn);
		conn.index = c.connected_scheduler_index;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCHED_GET, &conn, sizeof conn);
		if (rc != 0)
			return rc;   /* "Can't get scheduler configuration" — before the create, nothing to undo */
		c.level = conn.level + 1u;
	}
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCHED_CREATE, &c, sizeof c);
	if (rc != 0)
		goto sched_delete;
	if (ani) {
		u32 e = epn;   /* gpe_epn */
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_EGRESS_PORT_ENABLE, &e, sizeof e);
		if (rc != 0)
			goto sched_delete;
	}
	if (c.use_regular && sched_index == OMCID_SCHED_DS_TBS) {
		struct gpe_token_bucket_shaper s;
		rc = tbs_id_map(ctx, OMCID_SCHED_DS_TBS_ID, &tbs);
		if (rc != 0)
			goto sched_delete;   /* "Can't get Token bucket shaper index!" */
		s.index = tbs;
		s.tbs_scheduler_block_input = OMCID_TBS_DS_INPUT;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_TBS_CREATE, &s, sizeof s);
		if (rc != 0)
			goto sched_delete;   /* "Can't create Token bucket shaper!" (the 128 mapping stays, as stock) */
	}
	return OMCI_API_SUCCESS;
sched_delete:
	{
		u32 i = sched_index;   /* gpe_scheduler_idx */
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_SCHED_DELETE, &i, sizeof i);
	}
	return rc;
}

int omci_api_traffic_scheduler_update(struct omci_ctx *ctx, u16 me_id, u16 tcont_ptr, u16 sched_ptr, u8 policy,
				      u8 priority_weight)
{
	struct gpe_scheduler_cfg c;
	int rc;
	(void)tcont_ptr; (void)sched_ptr; (void)policy;
	memset(&c, 0, sizeof c);
	c.index = me_id & 0xffu;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCHED_CFG_GET, &c, sizeof c);
	if (rc != 0)
		return rc;
	c.weight = priority_weight;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SCHED_CFG_SET, &c, sizeof c);
}

int omci_api_traffic_scheduler_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 tbs = 0, i;
	if ((me_id & 0x7fu) == OMCID_SCHED_DS_TBS &&
	    omci_qos_map_index_get(ctx, QOS_MAP_PQ_TBS, OMCID_SCHED_DS_TBS_ID, &tbs) == OMCI_API_SUCCESS) {
		struct gpe_token_bucket_shaper s;
		s.index = tbs;
		s.tbs_scheduler_block_input = OMCID_TBS_DS_INPUT;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_TBS_DELETE, &s, sizeof s);
	}
	i = me_id & 0xffu;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SCHED_DELETE, &i, sizeof i);
}

int plat_port_of(const struct plat *p, u32 uni, u8 *port)
{
	if (!p || uni >= p->portmap.cnt_lport || uni >= sizeof p->portmap.map)
		return PLAT_FAILED;
	*port = p->portmap.map[uni];
	return PLAT_OK;
}

int omci_api_priority_scale_get(struct omci_ctx *ctx, u32 *scale)
{
	struct me *g2 = ctx && ctx->mib ? mib_me_find(ctx->mib, 257, 0) : NULL;
	struct gpe_cfg cfg;
	u16 sf = g2 ? OMCID_PQ_SCALE_OWN : 0u;
	int rc;
	if (sf) {
		*scale = sf;
		return OMCI_API_SUCCESS;
	}
	memset(&cfg, 0, sizeof cfg);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_CFG_GET, &cfg, sizeof cfg);
	if (rc != 0) {
		*scale = 1;
		return rc;
	}
	*scale = cfg.gem_blk_len ? cfg.gem_blk_len : OMCID_PQ_SCALE_OWN;
	return OMCI_API_SUCCESS;
}

static u32 pq_threshold(const struct omci_pq_params *p, u16 value, u32 scale)
{
	u32 t = (u32)(value * scale) >> 9;
	return p->longer && t < OMCID_PQ_LONG ? MIN(2u * t, OMCID_PQ_LONG) : t;
}

static void pq_thresholds(struct gpe_equeue_cfg *c, const struct omci_pq_params *p, u32 scale)
{
	c->drop_threshold_yellow_min = pq_threshold(p, p->yellow_min, scale);
	c->drop_threshold_green_min = pq_threshold(p, p->green_min, scale);
	c->drop_threshold_yellow_max = pq_threshold(p, p->yellow_max, scale);
	c->drop_threshold_green_max = pq_threshold(p, p->green_max, scale);
}

int omci_api_priority_queue_update(struct omci_ctx *ctx, u16 me_id, const struct omci_pq_params *p)
{
	struct gpe_equeue_cfg c;
	u32 scale = 1;
	int rc;
	(void)omci_api_priority_scale_get(ctx, &scale);
	memset(&c, 0, sizeof c);
	c.index = me_id & 0xffu;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_CFG_GET, &c, sizeof c);
	if (rc != 0)
		return rc;
	c.enable = 1;
	c.weight = p->weight;
	c.wred_enable = 1;
	c.avg_weight = p->avg_coef < 15u ? p->avg_coef : 3u;
	pq_thresholds(&c, p, scale);
	c.drop_probability_green = (u32)p->prob_green * 16u + (u32)((15 * (int)p->prob_green + 255) >> 8);
	c.drop_probability_yellow = (u32)p->prob_yellow * 16u + (u32)((15 * (int)p->prob_yellow + 255) >> 8);
	if (p->early && !p->prob_green && c.drop_threshold_green_min == c.drop_threshold_green_max) {
		c.drop_threshold_green_min = MIN(OMCID_PQ_EARLY_FROM, c.drop_threshold_green_max * 2u / 5u);
		c.drop_probability_green = OMCID_PQ_EARLY_PROB;
		c.avg_weight = OMCID_PQ_EARLY_AVG;
	}
	c.coloring_mode = p->dpcm;
	c.reservation_threshold = OMCID_EQ_RESERVATION_THR;
	return omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_CFG_SET, &c, sizeof c);
}

int omci_api_priority_queue_create(struct omci_ctx *ctx, u16 me_id, u32 related_port, u16 sched_ptr,
				   const struct omci_pq_params *p)
{
	struct gpe_equeue_create q;
	bool up = (me_id & 0x8000u) != 0;
	u32 epn = related_port >> 16, sbid = sched_ptr & 0x7fu, tbs = 0;
	int rc;
	if (up && sched_ptr == 0)
		sbid = (OMCID_SCHED_INDEX_TCONT + epn) & 0xffu;
	memset(&q, 0, sizeof q);
	q.index = me_id & 0xffu;
	q.scheduler_input = (sbid << 3) + (related_port & 7u);
	q.egress_port_number = epn & 0xffu;
	if (!up) {
		u8 lport = 0, pport = 0;
		rc = omci_api_uni2lan(ctx, (u16)epn, &lport);
		if (rc != 0)
			return rc;
		rc = plat_port_of(ctx->plat, lport, &pport);
		if (rc != 0)
			return rc;
		q.egress_port_number = OMCID_UNI3_EGRESS_PORT - pport;
	}
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_CREATE, &q, sizeof q);
	if (rc != 0)
		return rc;
	rc = omci_api_priority_queue_update(ctx, me_id, p);
	if (rc != 0)
		return rc;
	if (!up)
		return OMCI_API_SUCCESS;
	rc = tbs_id_map(ctx, me_id, &tbs);
	if (rc != 0)
		return rc;
	{
		struct gpe_token_bucket_shaper s;
		s.index = tbs;
		s.tbs_scheduler_block_input = q.scheduler_input;
		return omci_api_issue(ctx, OMCID_IOC_GPE_TBS_CREATE, &s, sizeof s);
	}
}

int omci_api_priority_queue_destroy(struct omci_ctx *ctx, u16 me_id)
{
	struct gpe_equeue_create q;
	u32 tbs = 0, i;
	int rc;
	memset(&q, 0, sizeof q);
	q.index = me_id & 0xffu;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_GET, &q, sizeof q);
	if (rc != 0)
		return rc;
	if (omci_qos_map_index_get(ctx, QOS_MAP_PQ_TBS, me_id, &tbs) == OMCI_API_SUCCESS) {
		struct gpe_token_bucket_shaper s;
		s.index = tbs;
		s.tbs_scheduler_block_input = q.scheduler_input;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_TBS_DELETE, &s, sizeof s);
	}
	i = me_id & 0xffu;
	return omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_DELETE, &i, sizeof i);
}

int omci_api_priority_queue_alloc_size_get(struct omci_ctx *ctx, u16 me_id, const struct omci_pq_params *own, u16 *size)
{
	struct gpe_equeue_cfg c;
	u32 scale = 1, m, v;
	int rc = omci_api_priority_scale_get(ctx, &scale);
	if (rc != 0)
		return rc;
	memset(&c, 0, sizeof c);
	c.index = me_id & 0xffu;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_CFG_GET, &c, sizeof c);
	if (rc != 0)
		return rc;
	if (own)
		pq_thresholds(&c, own, scale);
	m = c.drop_threshold_green_max;
	if (m < c.drop_threshold_green_min)
		m = c.drop_threshold_green_min;
	if (m < c.drop_threshold_yellow_max)
		m = c.drop_threshold_yellow_max;
	if (m < c.drop_threshold_yellow_min)
		m = c.drop_threshold_yellow_min;
	v = scale ? (m << 9) / scale : 0xffffu;   /* scale is never 0 (scale_get: factor, gem_blk_len or 48) */
	*size = v < 0x10000u ? (u16)v : 0xffffu;
	return OMCI_API_SUCCESS;
}

/* ========================================================================= T-CONT (group 1 deferred) ======= */
int omci_api_tcont_set(struct omci_ctx *ctx, u16 me_id, u16 alloc_id)
{
	struct gpe_tcont t;
	u32 idx = 0, first_free = 0xff, pre;
	int rc;
	memset(&t, 0, sizeof t);
	if (omci_qos_map_index_get(ctx, QOS_MAP_TCONT, me_id, &idx) == OMCI_API_SUCCESS) {
		t.tcont_idx = idx;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_TCONT_GET, &t, sizeof t);
		if (rc != 0)
			return rc;
		t.alloc_id = alloc_id;
	} else {
		bool found = false;
		rc = 0;
		for (u32 i = 0; i < 32u; i++) {
			t.tcont_idx = i;
			rc = omci_api_issue(ctx, OMCID_IOC_GPE_TCONT_GET, &t, sizeof t);
			if (rc != 0)
				break;   /* "FIO_GPE_TCONT_GET failed" */
			if (t.alloc_id == alloc_id) {
				rc = omci_qos_map_explicit(ctx, QOS_MAP_TCONT, me_id, i);
				if (rc != 0)
					return rc;   /* "map failed %d -> %d" */
				found = true;
				break;
			}
			if (t.alloc_id == 0xffu && first_free == 0xffu)
				first_free = i;
		}
		if (!found) {
			if (first_free == 0xffu) {
				if (rc != 0)
					return rc;
				return OMCI_API_ERROR;
			}
			rc = omci_qos_map_explicit(ctx, QOS_MAP_TCONT, me_id, first_free);
			if (rc != 0)
				return rc;   /* "map failed %d -> %d (2)" */
			t.alloc_id = alloc_id;
			t.tcont_idx = first_free;
			t.pre_egress_port = 127u;
		}
	}
	alloc_id = (u16)t.alloc_id;
	pre = t.pre_egress_port;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_TCONT_GET, &t, sizeof t);
	if (rc != 0)
		return rc;
	t.reg_egress_port = me_id & 0xffu;
	t.pre_egress_port = pre;
	t.alloc_id = alloc_id;
	return omci_api_issue(ctx, OMCID_IOC_GPE_TCONT_SET, &t, sizeof t);
}

int omci_api_tcont_delete(struct omci_ctx *ctx, u16 me_id)
{
	u32 idx = 0;
	int rc = omci_qos_map_index_get(ctx, QOS_MAP_TCONT, me_id, &idx);
	if (rc == OMCI_API_NOT_FOUND)
		return OMCI_API_SUCCESS;
	if (rc != OMCI_API_SUCCESS)
		return rc;
	{
		struct gpe_tcont t;
		memset(&t, 0, sizeof t);
		t.tcont_idx = idx;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_TCONT_DELETE, &t, 4u);   /* 4 B: tcont_idx only */
	}
	return omci_qos_map_id_remove(ctx, QOS_MAP_TCONT, me_id);
}

/* ======================================================================= GEM-port table legs (group 1) ====== */
int omci_api_gem_port_us_add(struct omci_ctx *ctx, u16 gpix, u8 egress_queue_index)
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.id = OMCID_GPE_TBL_US_GEM_PORT;
	e.index = gpix;
	gte_set(&e, USG_VALID, 1);
	gte_set(&e, USG_EGRESS_QUEUE_INDEX, egress_queue_index);
	gte_set(&e, USG_QUEUE_MARKING, 1);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
}

int omci_api_gem_port_us_delete(struct omci_ctx *ctx, u16 gpix)
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.id = OMCID_GPE_TBL_US_GEM_PORT;
	e.index = gpix;
	return omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
}

int omci_api_gem_port_ds_delete(struct omci_ctx *ctx, u16 gpix)
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.id = OMCID_GPE_TBL_DS_GEM_PORT;
	e.index = gpix;
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

int omci_api_gem_port_ds_ingress_color_marking_set(struct omci_ctx *ctx, u16 gpix, u8 marking)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_INGRESS_COLOR, marking);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

int omci_api_gem_port_ds_prio_selection_modify(struct omci_ctx *ctx, u16 gpix, u8 enable, u16 prio)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_QUEUE_SEL_MODE, enable);
	gte_set(&e, DSG_EGRESS_QUEUE_OFF, prio);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

int omci_api_ani_exception_setup(struct omci_ctx *ctx, u8 gpix, u32 dir, u8 profile, u32 ing_set, u32 ing_clr,
				 u32 eg_set, u32 eg_clr)
{
	struct gpe_exception_profile_cfg p;
	struct gpe_ani_exception_cfg a;
	int rc;
	if (dir - 1u >= 3u)
		return OMCI_API_ERROR;
	memset(&p, 0, sizeof p);
	p.exception_profile = profile;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXC_PROFILE_CFG_GET, &p, sizeof p);
	if (rc != 0)
		return rc;
	p.ingress_exception_mask = (p.ingress_exception_mask | ing_set) & ~ing_clr;
	p.egress_exception_mask = (p.egress_exception_mask | eg_set) & ~eg_clr;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXC_PROFILE_CFG_SET, &p, sizeof p);
	if (rc != 0)
		return rc;
	memset(&a, 0, sizeof a);
	a.gem_port_index = gpix;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_ANI_EXC_CFG_GET, &a, sizeof a);
	if (rc != 0)
		return rc;
	a.gem_port_index = gpix;
	if (dir == 1u || dir == 3u)
		a.us_exception_profile = profile;
	if (dir == 2u || dir == 3u)
		a.ds_exception_profile = profile;
	return omci_api_issue(ctx, OMCID_IOC_GPE_ANI_EXC_CFG_SET, &a, sizeof a);
}

int omci_api_gemport_meter_delete(struct omci_ctx *ctx, u32 dir, u16 gpix, u16 me_id)
{
	struct gpe_table_entry e;
	enum omci_qos_map t;
	u32 meter = 0;
	int rc;
	if (dir - 1u >= 2u)
		return OMCI_API_ERROR;
	if (dir == 2u) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, DSG_METER_ID, 0);
		gte_set(&e, DSG_METER_EN, 0);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
		t = QOS_MAP_DS_METER;
	} else {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, USG_METER_ID, 0);
		gte_set(&e, USG_METER_EN, 0);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
		t = QOS_MAP_US_METER;
	}
	rc = omci_qos_map_index_get(ctx, t, me_id, &meter);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	(void)omci_api_traffic_descriptor_meter_detach(ctx, (u8)meter);
	(void)omci_api_meter_delete(ctx, (u8)meter);
	(void)omci_qos_map_id_remove(ctx, t, me_id);
	return OMCI_API_SUCCESS;
}

int omci_api_gemport_meter_add(struct omci_ctx *ctx, u32 dir, u16 gpix, u16 me_id, u16 td_ptr)
{
	struct omci_qos_td td;
	struct gpe_table_entry e;
	enum omci_qos_map t;
	u32 td_idx = 0, meter = 0;
	int rc;
	if (dir - 1u >= 2u)
		return OMCI_API_ERROR;
	rc = omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, td_ptr, &td_idx);
	if (rc != OMCI_API_SUCCESS) {
		(void)omci_api_gemport_meter_delete(ctx, dir, gpix, me_id);
		return rc;
	}
	rc = omci_api_traffic_descriptor_get(ctx, td_idx, &td);
	if (rc != 0)
		return rc;
	t = dir == 2u ? QOS_MAP_DS_METER : QOS_MAP_US_METER;
	rc = omci_qos_map_index_get(ctx, t, me_id, &meter);
	if (rc == OMCI_API_NOT_FOUND) {
		rc = omci_api_meter_create(ctx, &meter);
		if (rc != 0)
			return rc;
		if (omci_qos_map_explicit(ctx, t, me_id, meter) != OMCI_API_SUCCESS)
			return OMCI_API_ERROR;   /* "MAPPER_GEMPORTCTP_MEID_TO_METER_IDX: can't map" */
	} else if (rc != OMCI_API_SUCCESS) {
		return OMCI_API_ERROR;
	}
	rc = omci_api_traffic_descriptor_meter_attach(ctx, td_idx, (u8)meter);
	if (rc != 0)
		return rc;
	if (dir == 2u) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, DSG_METER_ID, meter);
		gte_set(&e, DSG_METER_EN, 1);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
	} else {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, USG_METER_ID, meter);
		gte_set(&e, USG_METER_EN, 1);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
	}
	return omci_api_meter_set(ctx, (u16)meter, &td);
}

int omci_api_gem_port_shaper_add(struct omci_ctx *ctx, u16 gpix, u16 queue_ptr, u16 td_ptr)
{
	u32 shaper = 0, td_idx = 0;
	int rc;
	(void)gpix;
	rc = omci_qos_map_index_get(ctx, QOS_MAP_PQ_TBS, queue_ptr, &shaper);
	if (rc != 0)
		return rc;
	rc = omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, td_ptr, &td_idx);
	if (rc != 0)
		return rc;
	rc = omci_api_traffic_descriptor_shaper_attach(ctx, td_idx, (u8)shaper);
	if (rc != 0)
		return rc;
	return omci_api_shaper_set(ctx, td_idx, shaper);
}

int omci_api_gemport_shaper_delete(struct omci_ctx *ctx, u16 gpix, u16 td_ptr)
{
	u32 td_idx = 0;
	int rc;
	(void)gpix;
	rc = omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, td_ptr, &td_idx);
	if (rc != 0)
		return rc;
	rc = omci_api_shaper_clean(ctx, td_idx);
	if (rc != 0)
		return rc;
	return omci_api_traffic_descriptor_shaper_detach(ctx, td_idx);
}

int omci_api_ani_pcp_set(struct omci_ctx *ctx, u8 enable)
{
	u32 sce[OMCID_SCE_CONSTANTS_WORDS];
	int rc;
	memset(sce, 0, sizeof sce);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sce, sizeof sce);
	if (rc != 0)
		return rc;
	sce[OMCID_SCE_ANI_PCP_EN_WORD] = enable;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sce, sizeof sce);
}

/* ======================================================= MAC bridge port meters (group 2's deferred arm) ===== */
int omci_api_bridge_port_meter_attach(struct omci_ctx *ctx, u32 td_idx, u16 me_id, bool ingress, u32 *meter_idx)
{
	enum omci_map_type t = ingress ? OMCI_MAP_BP_INGRESS_METER : OMCI_MAP_BP_EGRESS_METER;
	u32 meter = 0;
	int rc = omci_map_index_get(ctx, t, me_id, &meter);
	if (rc == OMCI_API_NOT_FOUND) {
		rc = omci_api_meter_create(ctx, &meter);
		if (rc != 0)
			return rc;
		if (omci_map_explicit(ctx, t, me_id, meter) != OMCI_API_SUCCESS)
			return OMCI_API_ERROR;   /* "MAPPER_MACBRIDGEPORT_MEID_TO_xxx_METER_IDX: can't map %d id" */
	} else if (rc != OMCI_API_SUCCESS) {
		return OMCI_API_ERROR;
	}
	rc = omci_api_traffic_descriptor_meter_attach(ctx, td_idx, (u8)meter);
	if (rc != 0)
		return rc;
	*meter_idx = meter;
	return OMCI_API_SUCCESS;
}
