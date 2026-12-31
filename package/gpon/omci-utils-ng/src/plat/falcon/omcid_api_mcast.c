/* SPDX-License-Identifier: GPL-2.0-only */
#include "plat/falcon/falcon.h"
#include "omcid_mcast.h"
#include "omcid_mcc.h"   /* the joins' exception row */
#include "omcid_vlan.h"
#include "omcid_qos.h"
#include "base/base.h"
#include <string.h>

/* the ANI exception meter's state: available, meter index (a u16), rate */
static struct { bool avail; u32 idx; u32 rate; } exc_meter;

void omci_api_mcast_reset(void)
{
	omci_mcast_map22_reset();
	memset(&exc_meter, 0, sizeof exc_meter);
}

int omci_api_gem_interworking_tp_op_state_get(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u8 *state)
{
	struct gpe_gem_port g;
	struct gpe_table_entry e;
	u32 ds_valid = 1, us_valid = 1;
	(void)me_id;
	memset(&g, 0, sizeof g);
	g.gem_port_id = gem_port_id;
	if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_GET, &g, (u32)sizeof g) != 0) {
		*state = 1;
		return 0;
	}
	if (g.data_direction & 2u) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, g.gem_port_index & 0xffffu, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0) {
			*state = 1;
			return OMCI_API_ERROR;
		}
		ds_valid = gte_get(&e, DSG_VALID);
	}
	if (g.data_direction & 1u) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, g.gem_port_index & 0xffffu, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0) {
			*state = 1;
			return OMCI_API_ERROR;
		}
		us_valid = gte_get(&e, USG_VALID);
	}
	*state = (ds_valid && us_valid) ? 0 : 1;
	return 0;
}


/* ===================================================================== the ANI exception meter (309 / 65531) ====== */
#define EXC_METER_RATE_INIT 320000u
#define EXC_METER_BURST     240000u
#define EXC_METER_MODE      2u
#define EXC_METER_PPS_INIT  40u
#define EXC_METER_PPS_MAX   110u
#define EXC_METER_BPS_PER_PKT 8000u

static int exc_meter_get(struct omci_ctx *ctx, struct gpe_meter_cfg *m)
{
	int rc;
	memset(m, 0, sizeof *m);
	m->index = exc_meter.idx & 0xffffu;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_GET, m, (u32)sizeof *m);
	if (rc == -3011)
		return -3;
	m->color_aware &= 0xffu;
	m->mode &= 0xffu;
	return rc;
}

int omci_api_ani_exception_meter_create(struct omci_ctx *ctx)
{
	struct gpe_meter_cfg m;
	u32 sce[OMCID_SCE_CONSTANTS_WORDS], idx = 0;
	int rc;
	if (exc_meter.avail)
		return -3;
	rc = omci_api_meter_create(ctx, &idx);
	if (rc != 0)
		return rc;
	memset(&m, 0, sizeof m);
	m.index = idx;
	m.cir = m.pir = EXC_METER_RATE_INIT;
	m.cbs = m.pbs = EXC_METER_BURST;
	m.mode = EXC_METER_MODE;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, (u32)sizeof m);
	if (rc == 0) {
		memset(sce, 0, sizeof sce);
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sce, (u32)sizeof sce);
	}
	if (rc == 0) {
		sce[15] = idx;
		sce[16] = 1;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sce, (u32)sizeof sce);
	}
	if (rc != 0) {
		(void)omci_api_meter_delete(ctx, (u8)idx);
		return rc;
	}
	exc_meter.avail = true;
	exc_meter.idx = idx;
	exc_meter.rate = EXC_METER_PPS_INIT;
	return 0;
}

int omci_api_ani_exception_meter_adopt(struct omci_ctx *ctx)
{
	struct gpe_meter_cfg m;
	u32 sce[OMCID_SCE_CONSTANTS_WORDS];
	int rc;
	memset(&exc_meter, 0, sizeof exc_meter);
	memset(sce, 0, sizeof sce);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sce, (u32)sizeof sce);
	if (rc != 0)
		return rc;
	if (sce[16] != 0) {
		memset(&m, 0, sizeof m);
		m.index = sce[15];
		if (omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_GET, &m, (u32)sizeof m) == 0) {
			memset(&m, 0, sizeof m);
			m.index = sce[15];
			m.cir = m.pir = EXC_METER_RATE_INIT;
			m.cbs = m.pbs = EXC_METER_BURST;
			m.mode = EXC_METER_MODE;
			rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, (u32)sizeof m);
			if (rc != 0)
				return rc;
			exc_meter.avail = true;
			exc_meter.idx = sce[15];
			exc_meter.rate = EXC_METER_PPS_INIT;
			return 0;
		}
	}
	return omci_api_ani_exception_meter_create(ctx);
}

bool omci_api_ani_exception_meter_avail(u32 *idx)
{
	if (idx)
		*idx = exc_meter.idx;
	return exc_meter.avail;
}

int omci_api_ani_exception_meter_reset(struct omci_ctx *ctx)
{
	struct gpe_meter_cfg m;
	int rc;
	if (!exc_meter.avail)
		return 0;
	rc = exc_meter_get(ctx, &m);
	if (rc != 0)
		return rc;
	m.index = exc_meter.idx & 0xffffu;
	m.cir = m.pir = EXC_METER_RATE_INIT;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, (u32)sizeof m);
	if (rc == 0)
		exc_meter.rate = EXC_METER_PPS_INIT;
	return rc;
}

int omci_api_ani_exception_meter_rate_update(struct omci_ctx *ctx, u32 rate)
{
	struct gpe_meter_cfg m;
	int rc;
	if (!exc_meter.avail)
		return -3;
	rc = exc_meter_get(ctx, &m);
	if (rc != 0)
		return rc;
	if (!(exc_meter.rate < rate))
		return 0;
	exc_meter.rate = rate >= EXC_METER_PPS_MAX + 1u ? EXC_METER_PPS_MAX : rate;
	m.index = exc_meter.idx & 0xffffu;
	m.cir = m.pir = exc_meter.rate * EXC_METER_BPS_PER_PKT;
	return omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, (u32)sizeof m);
}

/* ============================================================== 310: the subscriber port's multicast ext-VLAN ====== */
/* the 1044-B ext-VLAN buffer, laid out as the VLAN group's (omcid_api_vlan.c struct gpe_ext_vlan_buf: DWARF gpe_ext_vlan) */
struct mc_ev_buf {
	u32 index;
	u32 max_vlans;
	u32 evt[2];                    /* w0 = output_tpid << 16 | input_tpid */
	u32 rule[OMCID_EXT_VLAN_RULES][2];
	u32 treat[OMCID_EXT_VLAN_RULES][2];
	u16 num_valid_rules;
	u16 pad;
};
_Static_assert(sizeof(struct mc_ev_buf) == OMCID_EXT_VLAN_BUF, "gpe_ext_vlan GET union is 1044 B");

/* byte k (0..7) of one 8-B rule / treatment, in the native-word model (byte 0 = the MSB of word 0) */
static void evb_set(u32 *w2, u32 k, u8 v)
{
	u32 sh = (3u - (k & 3u)) * 8u;
	w2[k >> 2] = (w2[k >> 2] & ~(0xffu << sh)) | ((u32)v << sh);
}

static const u8 mc_ds_tpl[7][24] = {
	{ 0x0f,0,0x00,0x00,0x00,0,1,1, 0x0f,0,0x00,0x00,0x00,0,1,1, 0x0f,0,0x00,0x00,0x00,0,1,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,0,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0x09,0,0xff,0xff,0x03,0,1,1, 0x09,0,0xff,0xff,0x03,0,1,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,0,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0x09,0,0xff,0xff,0x03,0,1,1, 0x09,0,0xff,0xff,0x03,0,1,0 },
};
static const u8 mc_us_tpl[3][24] = {
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,0,1, 0xff,0,0xff,0xff,0x06,0,0,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0x09,0,0xff,0xff,0x03,0,1,1, 0x09,0,0xff,0xff,0x03,0,1,0 },
};

static void mc_treatments(u16 tci, const u8 *tpl, struct mc_ev_buf *b)
{
	u32 pcp = (u32)tci >> 13, vid_tci = tci & 0xfffu;
	for (u32 k = 0; k < 3; k++, tpl += 8) {
		u32 *t = b->treat[k];
		u32 prio = tpl[0] == 0xff ? (pcp & 15u) : (tpl[0] & 15u);
		u32 tv = (u32)tpl[2] << 8 | tpl[3];
		u32 vid = (tv == 0xffffu ? vid_tci : tv) & 0x1fffu;
		t[0] = t[1] = 0;
		evb_set(t, 7, 0x0f);
		evb_set(t, 3, (u8)(((vid & 15u) << 4) | prio));
		evb_set(t, 2, (u8)(vid >> 4));
		evb_set(t, 1, (u8)(((vid >> 12) & 1u) | ((tpl[4] & 7u) << 1)));
		evb_set(t, 4, (u8)((tpl[5] & 1u) | ((tpl[6] & 1u) << 1) | ((tpl[7] & 1u) << 2) | 0x80u));
	}
}

static int mc_rules_set(bool ds, u8 ctrl, u16 tci, struct mc_ev_buf *b)
{
	static const u8 rule_b3[3] = { 1, 2, 4 };
	if (ctrl == 0) {
		b->num_valid_rules = 0;
		return 0;
	}
	if (ds ? ctrl >= 8 : (ctrl >= 4 && ctrl != OMCID_MC_US_STRIP))
		return OMCI_API_ERROR;
	for (u32 r = 0; r < 3; r++) {
		b->rule[r][0] = b->rule[r][1] = 0;
		evb_set(b->rule[r], 3, rule_b3[r]);
		evb_set(b->rule[r], 4, 0xa0);
	}
	mc_treatments(tci, ds ? mc_ds_tpl[ctrl - 1u] : ctrl == OMCID_MC_US_STRIP ? mc_ds_tpl[0] : mc_us_tpl[ctrl - 1u], b);
	b->num_valid_rules = 3;
	return 0;
}

int omci_api_mcast_ext_vlan_set(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 us_ctrl, u16 us_tci, u8 ds_ctrl, u16 ds_tci)
{
	const u8 ctrl[2] = { us_ctrl, ds_ctrl };
	const u16 tci[2] = { us_tci, ds_tci };
	u32 idx[2] = { 0, 0 };
	u8 set[2] = { 0, 0 };
	u32 key = 0x01350000u | me_id;
	for (u32 d = 0; d < 2; d++) {
		struct mc_ev_buf b;
		int rc;
		if (ctrl[d] == 0)
			continue;
		if (omci_api_ext_vlan_idx_get(ctx, key, (u8)d, &idx[d]) != 0)
			return OMCI_API_ERROR;
		memset(&b, 0, sizeof b);
		b.index = idx[d];
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_GET, &b, (u32)sizeof b);
		if (rc != 0)
			return rc;
		rc = mc_rules_set(d == 1, ctrl[d], tci[d], &b);
		if (rc != 0)
			return rc;
		b.evt[0] = 0x81008100u;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_SET, &b, (u32)sizeof b);
		if (rc != 0)
			return rc;
		set[d] = 1;
	}
	return omci_api_lan_port_ext_vlan_mc_set(ctx, lan, set[1], (u8)idx[1], set[0], (u8)idx[0]);
}

int omci_api_mcast_ext_vlan_clear(struct omci_ctx *ctx, u16 me_id, u16 lan)
{
	u32 key = 0x01350000u | me_id;
	for (u8 d = 0; d < 2; d++) {
		u32 idx;
		if (omci_api_ext_vlan_idx_release(ctx, key, d, &idx) == OMCI_API_SUCCESS) {
			int rc = omci_api_ext_vlan_delete(ctx, idx);
			if (rc != 0)
				return rc;
		}
	}
	return omci_api_lan_port_ext_vlan_mc_set(ctx, lan, 0, 0, 0, 0);
}

/* the LAN port's multicast pair READ BACK from the hardware row (table 67) — 1 when
 * its four fields are exactly what omci_api_mcast_ext_vlan_set(me_id, lan, us_ctrl,., ds_ctrl,.) leaves: a direction with a
 * control enabled at the entry mapped for key 309 << 16 | me_id, a direction with control 0 disabled at index 0; 0 when they
 * are not (another writer's pair, a write that did not take); < 0 the row could not be read. The judge of "the pair is this
 * subscriber's" (omcid_place.c tv_realise). Not for a subscriber under a ZTE ME 65282, whose own builder writes the egress pair
 * with the ZTE key's entry. */
int omci_api_mcast_ext_vlan_check(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 us_ctrl, u8 ds_ctrl)
{
	struct gpe_table_entry e;
	const u8 ctrl[2] = { us_ctrl, ds_ctrl };
	u32 key = 0x01350000u | me_id;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan & 0xffffu, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	for (u8 d = 0; d < 2; d++) {
		u32 en = d ? gte_get(&e, LP_EXT_VLAN_MC_EN_EGRESS) : gte_get(&e, LP_EXT_VLAN_MC_EN_INGRESS);
		u32 at = d ? gte_get(&e, LP_EXT_VLAN_MC_INDEX_EGRESS) : gte_get(&e, LP_EXT_VLAN_MC_INDEX_INGRESS);
		u32 idx;
		if (!ctrl[d]) {
			if (en || at)
				return 0;
		} else if (omci_api_ext_vlan_idx_lookup(key, d, &idx) != OMCI_API_SUCCESS || !en || at != (idx & 0x7fu)) {
			return 0;
		}
	}
	return 1;
}

int omci_api_lan_port_plain_egress_on(struct omci_ctx *ctx, u16 lan)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	return gte_get(&e, LP_EXT_VLAN_ENABLE_EGRESS) ? 1 : 0;
}

/* (the gpe_lan_port_table (PE 67) MC ext-VLAN fields LP_EXT_VLAN_MC_*: omcid_vlan.h, beside the LAN row's plain ones) */

int omci_api_lan_port_ext_vlan_mc_set(struct omci_ctx *ctx, u32 lan, u8 egress_en, u8 egress_idx, u8 ingress_en,
				      u8 ingress_idx)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan & 0xffffu, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LP_EXT_VLAN_MC_EN_EGRESS, egress_en & 1u);
	gte_set(&e, LP_EXT_VLAN_MC_INDEX_EGRESS, egress_idx & 0x7fu);
	gte_set(&e, LP_EXT_VLAN_MC_EN_INGRESS, ingress_en & 1u);
	gte_set(&e, LP_EXT_VLAN_MC_INDEX_INGRESS, ingress_idx & 0x7fu);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

int omci_api_lan_port_ext_vlan_mc_egress_set(struct omci_ctx *ctx, u32 lan, u8 en, u8 idx)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan & 0xffffu, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LP_EXT_VLAN_MC_EN_EGRESS, en & 1u);
	gte_set(&e, LP_EXT_VLAN_MC_INDEX_EGRESS, idx & 0x7fu);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

int omci_api_mcast_zte_ext_vlan_clear(struct omci_ctx *ctx, u16 me_id, u16 lan)
{
	u32 idx;
	if (omci_api_ext_vlan_idx_release(ctx, 0xff020000u | me_id, 1, &idx) == OMCI_API_SUCCESS) {
		int rc = omci_api_ext_vlan_delete(ctx, idx);
		if (rc != 0)
			return rc;
	}
	return omci_api_lan_port_ext_vlan_mc_egress_set(ctx, lan, 0, 0);
}

/* ========================================================== 310 + ZTE ME 65282: the subscriber's DS MC ext-VLAN ====== */
static const u8 zte_tpl_c1[24] = { 0x00, 0x01, 0x00, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00,
				   0x00, 0x00, 0x01, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00 };
static const u8 zte_tpl_c2[24] = { 0x00, 0x01, 0x00, 0x00, 0x09, 0x00, 0xff, 0xff, 0x01, 0x01, 0x01, 0x00,
				   0x00, 0x00, 0x01, 0x01, 0x09, 0x00, 0xff, 0xff, 0x01, 0x01, 0x00, 0x00 };

static void zte_rule(struct mc_ev_buf *b, const u8 *t, u16 filt, u16 vid)
{
	u32 *r = b->rule[b->num_valid_rules], *tr = b->treat[b->num_valid_rules];
	r[0] = r[1] = 0;
	tr[0] = tr[1] = 0;
	evb_set(r, 3, (u8)((t[0] & 1u) | ((t[1] & 1u) << 1) | ((t[2] & 1u) << 2)));
	evb_set(r, 0, (u8)((filt >> 11) & 1u));
	evb_set(r, 1, (u8)(filt >> 3));
	evb_set(r, 2, (u8)(((filt & 7u) << 5) | ((t[3] & 1u) << 4)));
	evb_set(r, 4, 0x80);
	evb_set(tr, 7, 0x0f);
	evb_set(tr, 3, (u8)(((vid & 15u) << 4) | (t[4] & 15u)));
	evb_set(tr, 2, (u8)(vid >> 4));
	evb_set(tr, 1, (u8)(((vid >> 12) & 1u) | ((t[8] & 7u) << 1)));
	evb_set(tr, 4, (u8)(((t[9] & 1u) << 1) | ((t[10] & 1u) << 2)));
	b->num_valid_rules++;
}

int omci_api_mcast_zte_ext_vlan_set(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 ctrl, u8 n, const u8 *rows)
{
	const u8 *tpl;
	struct mc_ev_buf b;
	u32 idx = 0;
	int rc;
	if (ctrl == 1)
		tpl = zte_tpl_c1;
	else if (ctrl == 2)
		tpl = zte_tpl_c2;
	else
		return omci_api_lan_port_ext_vlan_mc_egress_set(ctx, lan, 0, 0);
	if (omci_api_ext_vlan_idx_get(ctx, 0xff020000u | me_id, 1, &idx) != 0)
		return OMCI_API_ERROR;
	memset(&b, 0, sizeof b);
	b.index = idx;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_GET, &b, (u32)sizeof b);
	if (rc != 0)
		return rc;
	if (n >= 7u || b.max_vlans < 2u * n)
		return OMCI_API_ERROR;
	b.evt[0] = 0x81008100u;   /* output_tpid @8, input_tpid @10 */
	b.num_valid_rules = 0;
	for (u32 e = 0; e < 2; e++, tpl += 12) {
		u16 tvid = (u16)((u32)tpl[6] << 8 | tpl[7]);
		if (tpl[3] != 0 || tvid == 0xffffu) {
			for (u32 i = 0; i < n; i++) {
				const u8 *row = rows + 4u * i;
				u16 filt = (u16)((u32)row[0] << 8 | row[1]), y = (u16)((u32)row[2] << 8 | row[3]);
				zte_rule(&b, tpl, filt, tvid == 0xffffu ? (u16)(y & 0xfffu) : (u16)(tvid & 0x1fffu));
			}
		} else {
			zte_rule(&b, tpl, 0, tvid == 0xffffu ? 0 : (u16)(tvid & 0x1fffu));
		}
	}
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_SET, &b, (u32)sizeof b);
	if (rc != 0)
		return rc;
	return omci_api_lan_port_ext_vlan_mc_egress_set(ctx, lan, 1, (u8)idx);
}


/* =================================================================== the multicast core's requests (omcid_mcc.c) == */
struct mc_port4 { u32 dir, fid, lport, igmp; u8 ip[4]; };
struct mc_port6 { u32 dir, fid, lport, igmp; u8 ip[16]; };
_Static_assert(sizeof(struct mc_port4) == 20, "gpe_ipv4_mc_port is 20 B");
_Static_assert(sizeof(struct mc_port6) == 32, "gpe_ipv6_mc_port is 32 B");
struct mc_filter4 { u32 one, fid, bridge, port_map, igmp; u8 ip[4]; u32 include, count; struct omci_mc_src src[8]; };
struct mc_filter6 { u32 one, fid, bridge, port_map, igmp; u8 ip[16]; u32 include, count; struct omci_mc_src src[8]; };
_Static_assert(sizeof(struct mc_filter4) == 192, "the IPv4 MC filter is 192 B");
_Static_assert(sizeof(struct mc_filter6) == 204, "the IPv6 MC filter is 204 B");

static bool dev_ok(int rc) { return rc == 0 || rc == -3011 || rc == -4128 || rc == -4004; }

int omci_api_mc_port_set(struct omci_ctx *ctx, u32 dir, bool add, u8 port, u8 fid, bool v6, const u8 *da)
{
	int rc;
	if (v6) {
		struct mc_port6 m = { dir, fid, port, 1, { 0 } };
		memcpy(m.ip, da, 16);
		rc = omci_api_issue(ctx, add ? OMCID_IOC_GPE_IPV6_MC_PORT_ADD : OMCID_IOC_GPE_IPV6_MC_PORT_DELETE, &m, sizeof m);
	} else {
		struct mc_port4 m = { dir, fid, port, 1, { 0 } };
		memcpy(m.ip, da, 4);
		rc = omci_api_issue(ctx, add ? OMCID_IOC_GPE_IPV4_MC_PORT_ADD : OMCID_IOC_GPE_IPV4_MC_PORT_DELETE, &m, sizeof m);
	}
	return dev_ok(rc) ? 0 : rc;
}

int omci_api_vlan_fid_add(struct omci_ctx *ctx, u32 *v)
{
	return omci_api_issue(ctx, OMCID_IOC_GPE_VLAN_FID_ADD, v, sizeof *v);
}

int omci_api_mc_vlan_unaware_set(struct omci_ctx *ctx, u32 en)
{
	u32 sce[OMCID_SCE_CONSTANTS_WORDS];
	int rc;
	memset(sce, 0, sizeof sce);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sce, sizeof sce);
	if (rc != 0)
		return rc;
	sce[4] = en;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sce, sizeof sce);
}

int omci_api_mc_filter_set(struct omci_ctx *ctx, u8 fid, bool include, u32 bridge, u8 port_map, bool v6, const u8 *da,
			   const struct omci_mc_src *src, u32 n)
{
	union { struct mc_filter4 v4; struct mc_filter6 v6; } f;
	int rc;
	memset(&f, 0, sizeof f);
	f.v4.one = 1;
	f.v4.fid = fid;
	f.v4.bridge = bridge;
	f.v4.port_map = port_map;
	f.v4.igmp = 1;
	if (v6) {
		memcpy(f.v6.ip, da, 16);
		f.v6.include = include;
		f.v6.count = n;
		memcpy(f.v6.src, src, n * sizeof *src);
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_IPV6_MC_FILTER_ADD, &f.v6, sizeof f.v6);
	} else {
		memcpy(f.v4.ip, da, 4);
		f.v4.include = include;
		f.v4.count = n;
		memcpy(f.v4.src, src, n * sizeof *src);
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, &f.v4, sizeof f.v4);
	}
	return (rc == 0 || rc == -3011 || rc == -4004) ? 0 : rc;
}

int omci_api_mc_exception_queue_set(struct omci_ctx *ctx)
{
	u32 q[5] = { OMCID_MCC_EXC_INDEX, OMCID_MCC_EXC_QUEUE, 0, 0, 0 };
	return omci_api_issue(ctx, OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_SET, q, sizeof q);
}

const char *omci_api_mc_request_name(u32 cmd)
{
	static const struct { u32 cmd; const char *name; } REQ[] = {
		{ OMCID_IOC_GPE_IPV4_MC_PORT_ADD, "gpe_ipv4_mc_port_add" },
		{ OMCID_IOC_GPE_IPV4_MC_PORT_DELETE, "gpe_ipv4_mc_port_delete" },
		{ OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, "gpe_ipv4_mc_filter_add" },
		{ OMCID_IOC_GPE_IPV6_MC_PORT_ADD, "gpe_ipv6_mc_port_add" },
		{ OMCID_IOC_GPE_IPV6_MC_PORT_DELETE, "gpe_ipv6_mc_port_delete" },
		{ OMCID_IOC_GPE_IPV6_MC_FILTER_ADD, "gpe_ipv6_mc_filter_add" },
		{ OMCID_IOC_GPE_VLAN_FID_ADD, "gpe_vlan_fid_add" },
	};
	for (u32 k = 0; k < ARRAY_LEN(REQ); k++)
		if (REQ[k].cmd == cmd)
			return REQ[k].name;
	return NULL;
}
