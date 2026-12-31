/* SPDX-License-Identifier: GPL-2.0-only */
#include "plat/falcon/falcon.h"
#include "omcid_vlan.h"
#include "omcid_svc.h"
#include "omcid_place.h"
#include "omcid_pm.h"
#include "base/base.h"
#include <string.h>

/* ======================================================================================== the driver buffers == */
struct gpe_ext_vlan_buf {          /* 1044 B: the GET union; SET reads its first 1042 (DATA: DWARF gpe_ext_vlan) */
	u32 index;
	u32 max_vlans;
	u32 evt[2];                    /* extended_vlan_tbl: w0 = output_tpid << 16 | input_tpid; w1 = valid b31 | ptr b29..16 | dscp b2..0 */
	u32 rule[OMCID_EXT_VLAN_RULES][2];
	u32 treat[OMCID_EXT_VLAN_RULES][2];
	u16 num_valid_rules;
	u16 pad;
};
_Static_assert(sizeof(struct gpe_ext_vlan_buf) == OMCID_EXT_VLAN_BUF, "gpe_ext_vlan GET union is 1044 B");
_Static_assert(__builtin_offsetof(struct gpe_ext_vlan_buf, num_valid_rules) == EV_OFF_NUM_VALID, "num_valid_rules @0x410");

struct gpe_tagging_filter_create {
	u32 index;                      /* the out word: the new filter index */
	u32 count;
	u32 tci[64];
	u32 tci_mask;                   /* +0x108 */
	u32 pass_on_match;              /* +0x10c -> header bit 19 pass_on_match_enable (DWARF gpe_tagging_filter_table) */
	u32 tagged_drop;                /* +0x110 -> bit 18 tagged_drop_enable */
	u32 tagged_pass;                /* +0x114 -> bit 17 tagged_pass_enable */
};
_Static_assert(sizeof(struct gpe_tagging_filter_create) == 280, "tagging filter create is 280 B");

#define VMAP_CAP 128u
_Static_assert(VMAP_CAP >= OMCID_EXT_VLAN_ENTRIES, "a VLAN map holds every ext-VLAN entry the driver has");
struct vmap { u32 n; u32 id[VMAP_CAP]; u32 idx[VMAP_CAP]; };
enum { VM_EV_US, VM_EV_DS, VM_TFILTER, VM_NUM };
static struct vmap vmaps[VM_NUM];
static u8 ev_dscp_held[OMCID_EXT_VLAN_ENTRIES];

/* the ext-VLAN key whose table each GEM port's rows name (upstream and downstream), 0 = none; the LAN ports': omcid_map.c */
#define EV_GEMS 256u
static u32 ev_gem_run[EV_GEMS];

void omci_vlan_api_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	memset(vmaps, 0, sizeof vmaps);
	memset(ev_gem_run, 0, sizeof ev_gem_run);
	memset(ev_dscp_held, 0, sizeof ev_dscp_held);
}

static int vmap_get(u32 m, u32 id, u32 *idx)
{
	for (u32 i = 0; i < vmaps[m].n; i++)
		if (vmaps[m].id[i] == id) {
			*idx = vmaps[m].idx[i];
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_NOT_FOUND;
}

static int vmap_explicit(u32 m, u32 id, u32 idx)   /* 4.5.0 explicit_map: both keys free */
{
	struct vmap *v = &vmaps[m];
	for (u32 i = 0; i < v->n; i++)
		if (v->id[i] == id || v->idx[i] == idx)
			return OMCI_API_ERROR;
	if (v->n >= VMAP_CAP)
		return OMCI_API_ERROR;
	v->id[v->n] = id;
	v->idx[v->n] = idx;
	v->n++;
	return OMCI_API_SUCCESS;
}

static int vmap_remove(u32 m, u32 id)
{
	struct vmap *v = &vmaps[m];
	for (u32 i = 0; i < v->n; i++)
		if (v->id[i] == id) {
			v->n--;
			v->id[i] = v->id[v->n];
			v->idx[i] = v->idx[v->n];
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_NOT_FOUND;
}

static int ev_gem_write(struct omci_ctx *ctx, u32 key, u32 gpix, u8 us_en, u8 us_idx, u8 inc, u8 ds_en, u8 ds_idx)
{
	int rc = omci_api_us_gem_ext_vlan_set(ctx, gpix, us_en, us_idx, inc);
	if (rc == 0)
		rc = omci_api_ds_gem_ext_vlan_set(ctx, gpix, ds_en, ds_idx);
	if (rc == 0 && gpix < EV_GEMS)
		ev_gem_run[gpix] = key;
	return rc;
}

/* the GEM ports whose rows name `key`'s table name none, but the n in keep[] */
static int ev_gems_leave(struct omci_ctx *ctx, u32 key, const u32 *keep, u32 n)
{
	for (u32 g = 0; g < EV_GEMS; g++) {
		bool stays = ev_gem_run[g] != key;
		int rc;
		for (u32 i = 0; i < n && !stays; i++)
			stays = (keep[i] & 0xffffu) == g;
		if (!stays && (rc = ev_gem_write(ctx, 0, g, 0, 0, 0, 0, 0)) != 0)
			return rc;
	}
	return 0;
}

/* ============================================================================================= ext-VLAN core == */
static int ev_get(struct omci_ctx *ctx, u32 idx, struct gpe_ext_vlan_buf *b)
{
	memset(b, 0, sizeof *b);
	b->index = idx;
	return omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_GET, b, (u32)sizeof *b);
}

static int ev_set(struct omci_ctx *ctx, struct gpe_ext_vlan_buf *b)
{
	return omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_SET, b, (u32)sizeof *b);   /* stock hands 1044 (size word 0x414) */
}

static int ev_free_idx(struct omci_ctx *ctx, u32 *idx)
{
	struct gpe_ext_vlan_buf b;
	for (u32 i = 0; i < OMCID_EXT_VLAN_ENTRIES; i++) {
		int rc = ev_get(ctx, i, &b);
		if (rc != 0)
			return rc;
		if (!(b.evt[1] >> 31)) {
			*idx = i;
			return OMCI_API_SUCCESS;
		}
	}
	return OMCI_API_NOT_FOUND;
}

static int ev_create(struct omci_ctx *ctx, u32 idx)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	if (b.evt[1] >> 31)
		return OMCI_API_ERROR;
	if (idx * 64u >= 961u)
		return OMCI_API_ERROR;
	b.evt[1] |= 0x80000000u;
	b.max_vlans = OMCID_EXT_VLAN_RULES;
	b.evt[1] = (b.evt[1] & ~(0x3fffu << 16)) | (((idx << 6) & 0x3fffu) << 16);
	return ev_set(ctx, &b);
}

int omci_api_ext_vlan_idx_get(struct omci_ctx *ctx, u32 key, u8 ds, u32 *idx)
{
	u32 m = ds ? VM_EV_DS : VM_EV_US;
	int rc;
	if (vmap_get(m, key, idx) == OMCI_API_SUCCESS)
		return OMCI_API_SUCCESS;
	rc = ev_free_idx(ctx, idx);
	if (rc != 0)
		return rc;
	rc = vmap_explicit(m, key, *idx);
	if (rc != 0)
		return rc;
	return ev_create(ctx, *idx);
}

int omci_api_ext_vlan_idx_release(struct omci_ctx *ctx, u32 key, u8 ds, u32 *idx)
{
	u32 m = ds ? VM_EV_DS : VM_EV_US;
	(void)ctx;
	if (vmap_get(m, key, idx) != OMCI_API_SUCCESS)
		return OMCI_API_NOT_FOUND;
	return vmap_remove(m, key);
}

int omci_api_ext_vlan_idx_lookup(u32 key, u8 ds, u32 *idx)
{
	return vmap_get(ds ? VM_EV_DS : VM_EV_US, key, idx);
}

u8 omci_api_dscp_profile_create(struct omci_ctx *ctx, const u8 map[24])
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
		for (u32 k = 0; k < 3; k++, bit++)
			if (map[bit / 8u] & (0x80u >> (bit % 8u)))
				v |= (u8)(4u >> k);
		ctx->api.pcp[free_idx][g] = v;
	}
	return free_idx;
}

void omci_api_dscp_profile_delete(struct omci_ctx *ctx, u8 profile)
{
	if (profile < OMCID_DSCP_PROFILES && ctx->api.dscp[profile].ref)
		ctx->api.dscp[profile].ref--;
}

int omci_api_dscp_profile_add(struct omci_ctx *ctx, u8 profile)
{
	struct gpe_table_entry e;
	if (profile >= OMCID_DSCP_PROFILES)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < 64; i++) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_DSCP_DECODING, ((u32)profile << 6) | i,
					OMCID_GPE_SZ_DSCP_DECODING, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, DSCP_PCP, ctx->api.pcp[profile][i]);
		gte_set(&e, DSCP_COLOR, 0);
		gte_set(&e, DSCP_DE, 0);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DSCP_DECODING, &e);
	}
	return OMCI_API_SUCCESS;
}

static void ev_dscp_take(struct omci_ctx *ctx, u32 idx, u8 profile)
{
	u8 old;
	if (idx >= OMCID_EXT_VLAN_ENTRIES || profile >= OMCID_DSCP_PROFILES)
		return;
	old = ev_dscp_held[idx];
	ev_dscp_held[idx] = (u8)(profile + 1u);
	if (old)
		omci_api_dscp_profile_delete(ctx, (u8)(old - 1u));
}

int omci_api_ext_vlan_delete(struct omci_ctx *ctx, u32 idx)
{
	struct gpe_ext_vlan_buf b;
	u32 ptr;
	int rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	if (idx < OMCID_EXT_VLAN_ENTRIES && ev_dscp_held[idx]) {
		omci_api_dscp_profile_delete(ctx, (u8)(ev_dscp_held[idx] - 1u));
		ev_dscp_held[idx] = 0;
	}
	ptr = (b.evt[1] >> 16) & 0x3fffu;
	memset(&b, 0, sizeof b);
	b.index = idx;
	b.evt[1] = ptr << 16;
	b.max_vlans = OMCID_EXT_VLAN_RULES;
	return ev_set(ctx, &b);
}

static u16 ev_tpid(u16 tpid)
{
	return tpid ? tpid : 0x8100u;
}

static int ev_modify(struct omci_ctx *ctx, u32 idx, u16 in_tpid, u16 out_tpid, u8 dscp)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	b.evt[0] = (u32)out_tpid << 16 | in_tpid;
	if (dscp != 255)
		b.evt[1] = (b.evt[1] & ~7u) | (dscp & 7u);
	return ev_set(ctx, &b);
}

int omci_api_ext_vlan_rule_clear(struct omci_ctx *ctx, u8 ds, u32 idx)
{
	struct gpe_ext_vlan_buf b;
	int rc;
	(void)ds;   /* only printed */
	rc = ev_get(ctx, idx, &b);
	if (rc != 0 || b.num_valid_rules == 0)
		return rc;
	b.num_valid_rules = 0;
	return ev_set(ctx, &b);
}

int omci_api_ext_vlan_rule_delete(struct omci_ctx *ctx, u32 key, u8 ds, u32 rule)
{
	struct gpe_ext_vlan_buf b;
	u32 idx;
	int rc = omci_api_ext_vlan_idx_get(ctx, key, ds, &idx);
	if (rc != 0)
		return rc;
	rc = ev_get(ctx, idx, &b);
	if (rc != 0 || b.num_valid_rules == 0 || rule >= b.num_valid_rules)
		return rc;
	if (b.num_valid_rules >= OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;
	for (u32 i = rule; i + 1u < b.num_valid_rules; i++) {
		b.rule[i][0] = b.rule[i + 1][0];
		b.rule[i][1] = b.rule[i + 1][1];
		b.treat[i][0] = b.treat[i + 1][0];
		b.treat[i][1] = b.treat[i + 1][1];
	}
	b.num_valid_rules--;
	return ev_set(ctx, &b);
}

static const u16 ev_ety_val[EV_ETY_CODES + 1] = { 0, 0x0800, 0x8863, 0x0806, 0x86dd, 0x888e };

/* the action's Ethertype filter code: the one ETYn flag ev_ethertype set, 0 = none */
static u32 ev_ety_code(const u8 *a)
{
	for (u32 n = 1; n <= EV_ETY_CODES; n++)
		if (a[EVA_ETY1 + n - 1])
			return n;
	return 0;
}

static int ev_custom_ety(struct omci_ctx *ctx, u32 n)
{
	u32 w[8], v = ev_ety_val[n];
	memset(w, 0, sizeof w);
	if (omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_CUSTOM_GET, w, 32) != 0)
		return OMCI_API_ERROR;   /* "can't read custom vlan" */
	if ((w[n] & 0xffffu) == v)   /* w[n] = word 0x300 + n (DWARF gpe_ext_vlan_custom: ety1..5 = words 1..5) */
		return OMCI_API_SUCCESS;
	if ((w[n] & 0xffffu) != 0)
		return OMCI_API_ERROR;   /* slot n holds another Ethertype */
	w[n] = (w[n] & 0xffff0000u) | v;   /* the upper half (a mask: tse5.bin seeds 0xFFFF) and the other words as read */
	return omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET, w, 32u) != 0 ? OMCI_API_ERROR : 0;
}

int omci_api_ext_vlan_action_add(struct omci_ctx *ctx, u32 key, u8 ds, u32 entry, const u8 a[EVA_SIZE])
{
	struct gpe_ext_vlan_buf b;
	u32 idx, et, r0, r1, t0, t1;
	int rc;
	if (entry >= OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;
	rc = omci_api_ext_vlan_idx_get(ctx, key, ds, &idx);
	if (rc != 0)
		return rc;
	rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	et = ev_ety_code(a);
	if (et && ev_custom_ety(ctx, et) != 0)
		return OMCI_API_ERROR;
	r0 = (u32)(a[EVA_O_DE_FILTER] & 1) << 28 | (u32)(a[EVA_O_DE_EN] & 1) << 27 | (u32)(a[EVA_O_REG_TPID] & 1) << 26 |
	     (u32)(a[EVA_O_IN_TPID] & 1) << 25 | (get_be16(a + EVA_O_VID) & 0xfffu) << 13 | (u32)(a[EVA_O_VID_EN] & 1) << 12 |
	     (u32)(a[EVA_O_PRIO] & 7) << 9 | (u32)(a[EVA_O_PRIO_EN] & 1) << 8 | (u32)(a[EVA_TWO] & 1) << 2 |
	     (u32)(a[EVA_ONE] & 1) << 1 | (u32)(a[EVA_ZERO] & 1);
	r1 = (u32)(a[EVA_VALID] & 1) << 31 | (u32)(a[EVA_DEF] & 1) << 29 | (u32)(a[EVA_ETY5] & 1) << 25 |
	     (u32)(a[EVA_ETY4] & 1) << 24 | (u32)(a[EVA_ETY3] & 1) << 23 | (u32)(a[EVA_ETY2] & 1) << 22 |
	     (u32)(a[EVA_ETY1] & 1) << 21 | (u32)(a[EVA_I_DE_FILTER] & 1) << 20 | (u32)(a[EVA_I_DE_EN] & 1) << 19 |
	     (u32)(a[EVA_I_REG_TPID] & 1) << 18 | (u32)(a[EVA_I_IN_TPID] & 1) << 17 | (get_be16(a + EVA_I_VID) & 0xfffu) << 5 |
	     (u32)(a[EVA_I_VID_EN] & 1) << 4 | (u32)(a[EVA_I_PRIO] & 7) << 1 | (u32)(a[EVA_I_PRIO_EN] & 1);
	t0 = (u32)(a[EVA_TB_TPID] & 7) << 17 | (get_be16(a + EVA_TB_VID) & 0x1fffu) << 4 | (a[EVA_TB] & 15u);
	t1 = (u32)(a[EVA_VALID] & 1) << 31 | (u32)(a[EVA_INNER_NOT_GEN] & 1) << 26 | (u32)(a[EVA_OUTER_NOT_GEN] & 1) << 25 |
	     (u32)(a[EVA_DISCARD] & 1) << 24 | (u32)(a[EVA_TA_TPID] & 7) << 17 | (get_be16(a + EVA_TA_VID) & 0x1fffu) << 4 |
	     (a[EVA_TA] & 15u);
	if (entry < b.num_valid_rules)
		idx = entry;                                   /* "replace existing %s rule %d" */
	else if (b.num_valid_rules < OMCID_EXT_VLAN_RULES)
		idx = b.num_valid_rules++;                     /* "add new %s rule" */
	else
		idx = OMCID_EXT_VLAN_RULES;                    /* full: nothing written, SET anyway */
	if (idx < OMCID_EXT_VLAN_RULES) {
		b.rule[idx][0] = r0;
		b.rule[idx][1] = r1;
		b.treat[idx][0] = t0;
		b.treat[idx][1] = t1;
	}
	return ev_set(ctx, &b);
}

int omci_api_ext_vlan_rules_open(struct omci_ctx *ctx, u32 key, u8 ds, u32 k)
{
	struct gpe_ext_vlan_buf b;
	u32 idx;
	int rc = omci_api_ext_vlan_idx_get(ctx, key, ds, &idx);
	if (rc != 0)
		return rc;
	rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	if (b.num_valid_rules + k > OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;
	b.evt[0] = (u32)ev_tpid((u16)(b.evt[0] >> 16)) << 16 | ev_tpid((u16)b.evt[0]);
	for (u32 i = b.num_valid_rules; i-- > 0;) {
		memcpy(b.rule[i + k], b.rule[i], sizeof b.rule[0]);
		memcpy(b.treat[i + k], b.treat[i], sizeof b.treat[0]);
	}
	for (u32 i = 0; i < k; i++) {
		memset(b.rule[i], 0, sizeof b.rule[0]);
		memset(b.treat[i], 0, sizeof b.treat[0]);
	}
	b.num_valid_rules = (u16)(b.num_valid_rules + k);
	return ev_set(ctx, &b);
}

/* ... and the k head slots closed again (the rules after them move down; the freed tail zeroed). An entry the key does not
 * map: nothing to do (0) */
int omci_api_ext_vlan_rules_close(struct omci_ctx *ctx, u32 key, u8 ds, u32 k)
{
	struct gpe_ext_vlan_buf b;
	u32 idx, n;
	int rc;
	if (!k || vmap_get(ds ? VM_EV_DS : VM_EV_US, key, &idx) != OMCI_API_SUCCESS)
		return 0;
	rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	n = b.num_valid_rules;
	if (k > n)
		k = n;
	for (u32 i = 0; i + k < n; i++) {
		memcpy(b.rule[i], b.rule[i + k], sizeof b.rule[0]);
		memcpy(b.treat[i], b.treat[i + k], sizeof b.treat[0]);
	}
	for (u32 i = n - k; i < n; i++) {
		memset(b.rule[i], 0, sizeof b.rule[0]);
		memset(b.treat[i], 0, sizeof b.treat[0]);
	}
	b.num_valid_rules = (u16)(n - k);
	return ev_set(ctx, &b);
}

/* ====================================================================== LAN-port / GEM-port / bridge-port == */
int omci_api_lan_port_ext_vlan_set(struct omci_ctx *ctx, u32 lan, u8 egress_en, u8 egress_idx, u8 ingress_en,
				   u8 ingress_idx, u8 incremental)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LP_EXT_VLAN_ENABLE_EGRESS, egress_en);
	gte_set(&e, LP_EXT_VLAN_INDEX_EGRESS, egress_idx);
	gte_set(&e, LP_EXT_VLAN_ENABLE_INGRESS, ingress_en);
	gte_set(&e, LP_EXT_VLAN_INDEX_INGRESS, ingress_idx);
	gte_set(&e, LP_EXT_VLAN_INCREMENTAL, incremental);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

int omci_api_us_gem_ext_vlan_set(struct omci_ctx *ctx, u32 gpix, u8 en, u8 idx, u8 incremental)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix & 0xffffu, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, USG_EXT_VLAN_ENABLE, en);
	gte_set(&e, USG_EXT_VLAN_INDEX, idx);
	gte_set(&e, USG_EXT_VLAN_INCREMENTAL, incremental);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
}

int omci_api_ds_gem_ext_vlan_set(struct omci_ctx *ctx, u32 gpix, u8 en, u8 idx)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix & 0xffffu, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_EXT_VLAN_ENABLE, en);
	gte_set(&e, DSG_EXT_VLAN_INDEX, idx);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

int omci_api_bridge_port_leads(struct omci_ctx *ctx, u32 bp, enum omci_leads *to, u32 *idx)
{
	static const enum omci_leads kinds[4] = { OMCI_LEADS_LAN, OMCI_LEADS_NOWHERE, OMCI_LEADS_MAPPER, OMCI_LEADS_GEM };
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp & 0xffu, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return OMCI_API_ERROR;
	*to = kinds[gte_get(&e, BP_TP_TYPE)];
	*idx = gte_get(&e, BP_TP_POINTER);
	return OMCI_API_SUCCESS;
}

static int pm_itp_get(struct omci_ctx *ctx, u32 pm, u32 itp[8])
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm & 0xffffu, OMCID_GPE_SZ_PMAPPER, &e) != 0 ||
	    !gte_get(&e, PM_VALID))
		return OMCI_API_ERROR;
	for (u32 i = 0; i < 8; i++)
		itp[i] = gte_pm_itp_get(&e, i);
	return OMCI_API_SUCCESS;
}

int omci_api_vlan_table_set(struct omci_ctx *ctx, u32 key, bool down, u16 in_tpid, u16 out_tpid, const u8 dscp_map[24])
{
	u32 pc[5], idx;
	int rc;

	in_tpid = ev_tpid(in_tpid);
	out_tpid = ev_tpid(out_tpid);
	for (u32 d = 0; d < (down ? 2u : 1u); d++) {
		u8 profile;
		rc = omci_api_ext_vlan_idx_get(ctx, key, (u8)d, &idx);
		if (rc != 0)
			return rc;
		profile = omci_api_dscp_profile_create(ctx, dscp_map);
		if (profile < OMCID_DSCP_PROFILES)
			(void)omci_api_dscp_profile_add(ctx, profile);
		/* else stock prints "no more free dscp entries" and modifies with 255 (pointer unchanged) */
		rc = d == 0 ? ev_modify(ctx, idx, in_tpid, out_tpid, profile)
			    : ev_modify(ctx, idx, out_tpid, in_tpid, profile);
		if (rc != 0)
			return rc;   /* "Ext VLAN table modify failed" */
		ev_dscp_take(ctx, idx, profile);
	}
	memset(pc, 0, sizeof pc);
	if (omci_api_issue(ctx, OMCID_IOC_GPE_PARSER_CFG_GET, pc, (u32)sizeof pc) != 0)
		return OMCI_API_ERROR;   /* "Parser config update failed" */
	pc[3] = in_tpid;
	return omci_api_issue(ctx, OMCID_IOC_GPE_PARSER_CFG_SET, pc, (u32)sizeof pc) != 0 ? OMCI_API_ERROR : 0;
}

/* the entry of each way that is on, 0 for one that is off */
static void ev_idx(u32 key, bool up, bool down, u32 *us, u32 *ds)
{
	*us = *ds = 0;
	if (up)
		(void)vmap_get(VM_EV_US, key, us);
	if (down)
		(void)vmap_get(VM_EV_DS, key, ds);
}

int omci_api_vlan_gem(struct omci_ctx *ctx, u32 key, u32 gem, bool up, bool down, bool alone)
{
	u32 us, ds;
	int rc = alone ? ev_gems_leave(ctx, key, &gem, 1) : 0;
	ev_idx(key, up, down, &us, &ds);
	return rc != 0 ? rc : ev_gem_write(ctx, key, gem, up, (u8)us, 1, down, (u8)ds);
}

int omci_api_vlan_mapper(struct omci_ctx *ctx, u32 key, u32 mapper, bool down)
{
	u32 itp[8], us, ds;
	int rc = pm_itp_get(ctx, mapper & 0xffffu, itp);
	if (rc != 0)
		return rc;   /* "pMapper at index %u get failed" */
	ev_idx(key, true, down, &us, &ds);
	rc = ev_gems_leave(ctx, key, itp, 8);
	for (u32 i = 0; i < 8 && rc == 0; i++)
		if (itp[i] != 255)
			rc = ev_gem_write(ctx, key, itp[i], 1, (u8)us, 1, down, (u8)ds);
	return rc;
}

int omci_api_vlan_table_drop(struct omci_ctx *ctx, u32 key)
{
	u32 idx;
	for (u32 m = VM_EV_US; m <= VM_EV_DS; m++)
		if (vmap_get(m, key, &idx) == OMCI_API_SUCCESS) {
			int rc;
			(void)vmap_remove(m, key);
			rc = omci_api_ext_vlan_delete(ctx, idx);
			if (rc != 0)
				return rc;
		}
	return 0;
}

/* the entry's index is the chip's choice (ev_free_idx), so the core has to ask */
bool omci_api_vlan_table_there(u32 key)
{
	u32 x;
	return vmap_get(VM_EV_US, key, &x) == OMCI_API_SUCCESS || vmap_get(VM_EV_DS, key, &x) == OMCI_API_SUCCESS;
}

int omci_api_vlan_lan(struct omci_ctx *ctx, u32 lan, u32 key, bool up, bool down)
{
	u32 us, ds;
	ev_idx(key, up, down, &us, &ds);
	return omci_api_lan_port_ext_vlan_set(ctx, lan, down, (u8)ds, up, (u8)us, key != 0);
}

int omci_api_vlan_no_gems(struct omci_ctx *ctx, u32 key) { return ev_gems_leave(ctx, key, NULL, 0); }

int omci_api_ext_vlan_tag_oper_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 entry, u8 ds_mode)
{
	u32 key = omci_ext_vlan_key(171, me_id);
	if (entry >= OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;
	for (u32 d = 0; d < (ds_mode == 1 ? 1u : 2u); d++) {
		int rc = omci_api_ext_vlan_rule_delete(ctx, key, (u8)d, entry);
		if (rc != 0)
			return rc;
	}
	return 0;
}

int omci_api_ext_vlan_tag_oper_table_clear(struct omci_ctx *ctx, u16 me_id, u8 ds_mode)
{
	u32 key = omci_ext_vlan_key(171, me_id), idx;
	int rc = 0;
	for (u32 d = 0; d < (ds_mode == 1 ? 1u : 2u); d++) {
		rc = omci_api_ext_vlan_idx_get(ctx, key, (u8)d, &idx);
		if (rc != 0)
			return rc;
		(void)omci_api_ext_vlan_rule_clear(ctx, (u8)d, idx);
	}
	return rc;
}

int omci_api_sce_common_ip_handling(struct omci_ctx *ctx, u8 en)
{
	u32 sc[44];
	int rc;
	memset(sc, 0, sizeof sc);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sc, (u32)sizeof sc);
	if (rc != 0)
		return rc;
	sc[96 / 4] = en != 0;
	sc[80 / 4] = 1;
	return omci_api_full_fwd_set(ctx, sc);
}

int omci_api_vlan_filter_set(struct omci_ctx *ctx, u16 me_id, u32 bp, const struct omci_vlan_filter *f)
{
	struct gpe_tagging_filter_create c;
	struct gpe_table_entry e;
	u32 old, dir;
	int rc = vmap_get(VM_TFILTER, me_id, &old);
	if (rc == OMCI_API_SUCCESS) {
		u32 w = old;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_TAGGING_FILTER_DELETE, &w, (u32)sizeof w);
		if (rc != 0)
			return rc;
		(void)vmap_remove(VM_TFILTER, me_id);
	}
	memset(&c, 0, sizeof c);
	c.count = f->n;
	for (u32 k = 0; k < f->n; k++)
		c.tci[k] = f->tci[k];
	c.tci_mask = f->mask;
	c.pass_on_match = f->pass_on_match;
	c.tagged_drop = f->tagged_drop;
	c.tagged_pass = f->tagged_pass;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_TAGGING_FILTER_CREATE, &c, (u32)sizeof c);
	if (rc != 0)
		return rc;                          /* "VLAN tagging filter create failed, ret=%d" — the old one is gone */
	rc = vmap_explicit(VM_TFILTER, me_id, c.index);
	if (rc != 0)
		return rc;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp & 0xffffu, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return -6;
	dir = (f->in ? 1u : 0u) | (f->out ? 2u : 0u);
	if (gte_get(&e, BP_TP_TYPE) & 2u)
		dir = (dir >> 1) | ((dir & 1u) << 1);
	gte_set(&e, BP_INGRESS_UNTAGGED_DROP, f->untagged_drop);
	gte_set(&e, BP_EGRESS_UNTAGGED_DROP, f->untagged_drop);
	if (dir & 1u) {
		gte_set(&e, BP_TAGGING_FILTER_INGRESS, c.index);
		gte_set(&e, BP_TAGGING_INGRESS_EN, 1);
	} else {
		gte_set(&e, BP_TAGGING_INGRESS_EN, 0);
	}
	if (dir & 2u) {
		gte_set(&e, BP_TAGGING_FILTER_EGRESS, c.index);
		gte_set(&e, BP_TAGGING_EGRESS_EN, 1);
	} else {
		gte_set(&e, BP_TAGGING_EGRESS_EN, 0);
	}
	if (omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return -7;
	return 0;
}

int omci_api_vlan_filter_clear(struct omci_ctx *ctx, u16 me_id, const u32 *bp)
{
	struct gpe_table_entry e;
	u32 idx;
	int rc;
	if (bp) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, *bp & 0xffffu, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
			return -3;
		gte_set(&e, BP_TAGGING_INGRESS_EN, 0);
		gte_set(&e, BP_TAGGING_EGRESS_EN, 0);
		gte_set(&e, BP_TAGGING_FILTER_INGRESS, 0);
		gte_set(&e, BP_TAGGING_FILTER_EGRESS, 0);
		gte_set(&e, BP_INGRESS_UNTAGGED_DROP, 0);
		gte_set(&e, BP_EGRESS_UNTAGGED_DROP, 0);
		if (omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
			return -4;
	}
	if (vmap_get(VM_TFILTER, me_id, &idx) != OMCI_API_SUCCESS)
		return 0;
	{
		u32 w = idx;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_TAGGING_FILTER_DELETE, &w, (u32)sizeof w);
		if (rc != 0)
			return rc;
	}
	return vmap_remove(VM_TFILTER, me_id) == OMCI_API_SUCCESS ? 0 : -7;
}

static int ev78_get(struct omci_ctx *ctx, u32 idx, struct gpe_ext_vlan_buf *b, u16 num)
{
	int rc = ev_get(ctx, idx, b);
	if (rc != 0)
		return rc;
	if (!(b->evt[1] >> 31))
		return OMCI_API_ERROR;
	b->num_valid_rules = num;
	b->evt[0] = 0x81008100u;
	b->evt[1] &= ~7u;
	return 0;
}

/* treatment (T0, T1) "add one tag = tci": tagb 15, tagb TPID/VID 0; taga TPID 4, VID tci & 0xfff, prio tci >> 13 */
static void ev78_add_tag(struct gpe_ext_vlan_buf *b, u32 i, u16 tci, bool outer_not_generate)
{
	b->treat[i][0] = (b->treat[i][0] & ~(7u << 17) & 0xfffe000fu & ~0xfu) | 15u;
	b->treat[i][1] |= 1u << 26;                                  /* inner_not_generate */
	if (outer_not_generate)
		b->treat[i][1] |= 1u << 25;
	else
		b->treat[i][1] &= ~(1u << 25);
	b->treat[i][1] &= ~(1u << 24);                               /* discard 0 */
	b->treat[i][1] = (b->treat[i][1] & ~(7u << 17)) | (4u << 17);
	b->treat[i][1] = (b->treat[i][1] & 0xfffe000fu) | ((u32)(tci & 0xfffu) << 4);
	b->treat[i][1] = (b->treat[i][1] & ~0xfu) | ((u32)tci >> 13);
}

static int ev78_us_mode_1(struct omci_ctx *ctx, u32 idx, u16 tci)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev78_get(ctx, idx, &b, 1);
	if (rc != 0)
		return rc;
	b.rule[0][0] |= 1u | 2u;          /* zero_enable | one_enable */
	b.rule[0][1] |= 1u << 29;         /* def */
	ev78_add_tag(&b, 0, tci, true);
	return ev_set(ctx, &b);
}

static int ev78_us_mode_2(struct omci_ctx *ctx, u32 idx, u16 tci)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev78_get(ctx, idx, &b, 2);
	if (rc != 0)
		return rc;
	b.rule[0][0] |= 1u;               /* untagged */
	b.rule[0][1] |= 1u << 29;
	ev78_add_tag(&b, 0, tci, true);
	b.rule[1][0] |= 2u;               /* single tagged: the tag kept (outer generated), a new one added */
	b.rule[1][1] |= 1u << 29;
	ev78_add_tag(&b, 1, tci, false);
	return ev_set(ctx, &b);
}

static int ev78_ds_mode_1(struct omci_ctx *ctx, u32 idx)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev78_get(ctx, idx, &b, 3);
	if (rc != 0)
		return rc;
	b.rule[0][0] |= 1u;  b.rule[0][1] |= 1u << 29;
	b.rule[1][0] |= 2u;  b.rule[1][1] |= 1u << 29;
	b.rule[2][0] |= 4u;  b.rule[2][1] |= 1u << 29;
	for (u32 i = 0; i < 3; i++) {
		b.treat[i][0] |= 15u;                               /* tagb 15 */
		b.treat[i][1] |= 15u;                               /* taga 15 */
		b.treat[i][1] |= (i < 2 ? (1u << 26) : 0u) | (1u << 25);
		if (i == 2)
			b.treat[i][1] &= ~(1u << 26);                   /* double tagged: the inner tag generated */
	}
	return ev_set(ctx, &b);
}

int omci_api_vlan_tags_set(struct omci_ctx *ctx, u32 key, u8 us_mode, u16 us_tci, u8 ds_mode)
{
	u32 us, ds;
	int rc = 0;

	if (us_mode != 0) {
		if (omci_api_ext_vlan_idx_get(ctx, key, 0, &us) != 0)
			return OMCI_API_ERROR;
		if (us_mode == 1)
			rc = ev78_us_mode_1(ctx, us, us_tci);
		else if (us_mode == 2)
			rc = ev78_us_mode_2(ctx, us, us_tci);
	}
	if (ds_mode != 0) {
		if (omci_api_ext_vlan_idx_get(ctx, key, 1, &ds) != 0)
			return OMCI_API_ERROR;          /* "ExtVLAN index get failed" -> -1 */
		rc = ds_mode == 1 ? ev78_ds_mode_1(ctx, ds) : 0;
	}
	return rc != 0;
}

#define OMCID_IOC_GPE_VLAN_MODE_SET 0x800c0532u
void omcid_plat_nto1_vlan_set(struct omci_ctx *ctx, const struct omcid_pl_map *m, bool want)
{
	for (u32 i = 0; i < m->nsvc; i++) {
		const struct omcid_pl_svc *s = &m->svc[i];
		if (s->mc || s->video || s->absent_uni)
			continue;
		for (u32 g = 0; g < s->ngem; g++) {
			u32 gpix = 0;
			if (omci_pm_gemctp_gpix(ctx, s->gem[g].ctp, &gpix) == 0 && gpix < 256u) {
				u32 w[3] = { gpix, 0u, want ? 1u : 0u };
				(void)omci_api_issue(ctx, OMCID_IOC_GPE_VLAN_MODE_SET, w, (u32)sizeof w);
			}
		}
	}
}
