/* SPDX-License-Identifier: GPL-2.0-only */
/* plan_build.c — the MIB with the overlay in force -> the plan (plat_plan.h). It reads what the core holds and asks the chip nothing.
 * me->data holds the effective values (omcid_overlay.h); a port the placement made is a port like any other */
#include "omcid.h"
#include "omcid_equip.h"
#include "omcid_kb_ids.h"
#include "omcid_mcast.h"
#include "omcid_overlay.h"
#include "omcid_place.h"
#include "omcid_qos.h"
#include "omcid_table.h"
#include "omcid_uni.h"
#include "omcid_vlan.h"
#include "plat_plan.h"
#include <string.h>

/* ---- the keys: a thing the last plan had keeps its number, every other gets a new one ---- */
#define MEMO 1024u
struct memo { u64 what; u32 ident, gen, num; };
static struct { struct memo e[MEMO]; u32 n; } g_was, g_now;
static u32 g_num, g_plans;

/* `ident`: what makes it another thing when it changes */
static plat_key key_of(struct plan_room *r, const struct mib *mib, enum plat_kind kind, u16 cls, u16 inst, u32 ident)
{
	const u64 what = PLAT_KEY(kind, 0, cls, inst);
	u32 num = 0;
	for (u32 i = 0; i < g_now.n; i++)
		if (g_now.e[i].what == what)
			return PLAT_KEY(kind, g_now.e[i].num, cls, inst);
	for (u32 i = 0; i < g_was.n && !num; i++)
		if (g_was.e[i].what == what && g_was.e[i].ident == ident && g_was.e[i].gen == mib->gen)
			num = g_was.e[i].num;
	if (!num)
		num = ++g_num;
	if (g_now.n < MEMO)
		g_now.e[g_now.n++] = (struct memo){ what, ident, mib->gen, num };
	else
		r->p.unsaid |= PLAT_UNSAID_ROOM;
	return PLAT_KEY(kind, num, cls, inst);
}

static void dscp_map(u8 out[64], const u8 map[24])              /* 64 priorities of 3 bits, the first at the top (G.988 9.3.10) */
{
	for (u32 i = 0; i < 64; i++) {
		u32 bit = 3 * i, at = bit / 8, w = (u32)map[at] << 8 | (at + 1 < 24 ? map[at + 1] : 0u);
		out[i] = (u8)(w >> (13 - bit % 8) & 7u);
	}
}

/* ---- the VLAN rules ---- */
static struct plat_tag_is tag_is(const u8 *a, bool inner, u16 in_tpid)
{
	struct plat_tag_is t = { PLAT_ANY, PLAT_ANY, PLAT_ANY8, PLAT_ANY8 };
	if (a[inner ? EVA_I_VID_EN : EVA_O_VID_EN])
		t.vid = get_be16(a + (inner ? EVA_I_VID : EVA_O_VID)) & 0x0fffu;
	if (a[inner ? EVA_I_PRIO_EN : EVA_O_PRIO_EN])
		t.pcp = a[inner ? EVA_I_PRIO : EVA_O_PRIO] & 7u;
	if (a[inner ? EVA_I_IN_TPID : EVA_O_IN_TPID])
		t.tpid = in_tpid;
	else if (a[inner ? EVA_I_REG_TPID : EVA_O_REG_TPID])
		t.tpid = 0x8100u;
	if (a[inner ? EVA_I_DE_EN : EVA_O_DE_EN])
		t.de = a[inner ? EVA_I_DE_FILTER : EVA_O_DE_FILTER];
	return t;
}

/* a tag put on. A frame's only tag is both the action's outer and its inner one (G.988 9.3.13 names it the inner). false: the VLAN or
 * the priority is copied from a tag the frame has not got */
static bool tag_put(struct plat_tag_put *t, u32 tags, u32 prio, u32 vid, u32 tpid, u16 out_tpid)
{
	const u8 inner = tags == 2 ? PLAT_FROM_INNER : PLAT_FROM_OUTER;
	memset(t, 0, sizeof *t);
	if (prio <= 7u)
		t->pcp = (u8)prio;
	else
		t->pcp_from = prio == 8u ? inner : prio == 9u ? PLAT_FROM_OUTER : PLAT_FROM_DSCP;
	if (vid <= 4095u)
		t->vid = (u16)vid;
	else
		t->vid_from = vid == 4096u ? inner : PLAT_FROM_OUTER;
	/* the TPID's code: 0 / 1 copy it with the DE, 2 / 3 the table's with the DE copied, 4 0x8100, 6 / 7 the table's with DE 0 / 1 */
	t->tpid = tpid <= 1u || tpid == 4u || tpid == 5u ? 0x8100u : out_tpid;
	t->de = tpid == 7u;
	if (tags && tpid <= 1u)
		t->tpid_from = tpid ? PLAT_FROM_OUTER : inner;
	if (tags && tpid <= 3u)
		t->de_from = tpid & 1u ? PLAT_FROM_OUTER : inner;
	return tags || (t->vid_from == PLAT_FROM_VALUE && t->pcp_from != PLAT_FROM_OUTER);
}

/* one action: a rule for each number of tags it takes */
static void rule_put(struct plan_room *r, const u8 *a, u16 in_tpid, u16 out_tpid)
{
	static const u16 ety[6][2] = { { 0, 0 }, { 0x0800, 0 }, { 0x8863, 0x8864 }, { 0x0806, 0 }, { 0x86dd, 0 }, { 0x888e, 0 } };
	static const u8 takes[3] = { EVA_ZERO, EVA_ONE, EVA_TWO }, tag[2] = { EVA_TA, EVA_TB }, vid[2] = { EVA_TA_VID, EVA_TB_VID },
			tpid[2] = { EVA_TA_TPID, EVA_TB_TPID };
	for (u32 tags = 0; tags <= 2; tags++) {
		const bool keep_o = tags >= 1 && !a[EVA_OUTER_NOT_GEN], keep_i = tags == 2 && !a[EVA_INNER_NOT_GEN];
		struct plat_vrule *v;
		bool ok = true;
		if (!a[takes[tags]])
			continue;
		v = plan_take(r, r->rule, &r->nrule, PLAN_RULES, sizeof *v);
		if (!v)
			return;
		v->tags = tags;
		for (u32 i = 0; i < tags; i++)
			v->is[i] = tag_is(a, i == 1, in_tpid);
		for (u32 k = 1; k <= 5 && !v->neth; k++)
			if (a[EVA_ETY1 + k - 1]) {
				memcpy(v->eth, ety[k], sizeof v->eth);
				v->neth = ety[k][1] ? 2 : 1;
			}
		if ((v->drop = a[EVA_DISCARD] != 0))
			continue;
		for (u32 i = 0; i < 2; i++)
			if ((a[tag[i]] & 15u) <= 10u)
				ok = tag_put(&v->put[v->push++], tags, a[tag[i]] & 15u, get_be16(a + vid[i]) & 0x1fffu, a[tpid[i]] & 7u, out_tpid) && ok;
		v->pop = (u8)(keep_o ? 0 : keep_i ? 1 : tags);
		if (tags == 2 && keep_o && !keep_i) {           /* the inner tag alone goes: both off, the outer on again */
			v->pop = 2;
			ok = ok && v->push < 2 && tag_put(&v->put[v->push++], tags, 9, 4097, 1, out_tpid);
		}
		if (!ok) {                                      /* no rule rather than one that does something else */
			r->nrule--;
			r->p.unsaid |= PLAT_UNSAID_VLAN;
		}
	}
}

static struct plat_vset *set_open(struct plan_room *r, const struct mib *mib, bool down, u16 cls, u16 inst)
{
	struct plat_vset *s = plan_take(r, r->vset, &r->p.nvset, PLAN_VSETS, sizeof *s);
	if (s) {
		s->key = key_of(r, mib, down ? PLAT_K_VDOWN : PLAT_K_VUP, cls, inst, 0);
		s->r = r->rule + r->nrule;
	}
	return s;
}
static plat_key set_close(struct plan_room *r, struct plat_vset *s)
{
	s->n = r->nrule - (u32)(s->r - r->rule);
	return s->key;
}

/* a program's actions of one direction, the default rules behind all others */
static void prog_put(struct plan_room *r, const struct omcid_ev_prog *p, bool down, u16 in_tpid, u16 out_tpid)
{
	for (u32 pass = 0; pass < 2; pass++)
		for (u32 i = 0; i < (down ? p->nds : p->nus); i++) {
			const u8 *a = down ? p->ds[i] : p->us[i];
			if (a[EVA_VALID] && (a[EVA_DEF] != 0) == (pass == 1))
				rule_put(r, a, in_tpid, out_tpid);
		}
}

/* ME 171 `me`'s two sets: their keys */
static void sets_171(struct plan_room *r, struct omci_ctx *ctx, struct mib *mib, const struct me *me, plat_key *up, plat_key *down)
{
	static struct omcid_ev_prog p;
	u16 tp[2] = { 0x8100u, 0x8100u };                       /* the tag types it takes in and puts on, upstream; downstream the other way round */
	for (u32 i = 0; i < 2; i++)
		if (omcid_ev_tpid_run(me->instance, (u8)(3 + i)) && get_be16(me->data + 3 + 2 * i))
			tp[i] = get_be16(me->data + 3 + 2 * i);
	if (omcid_ev_prog_of(ctx, me->instance, &p) != 0) {
		r->p.unsaid |= PLAT_UNSAID_VLAN;
		return;
	}
	for (u32 d = 0; d < (me->data[7] == 1 ? 1u : 2u); d++) {   /* downstream mode 1: no rules downstream */
		struct plat_vset *s = set_open(r, mib, d, 171, me->instance);
		if (!s)
			return;
		dscp_map(s->dscp_prio, me->data + 26);
		prog_put(r, &p, d, tp[d], tp[!d]);
		*(d ? down : up) = set_close(r, s);
	}
}

/* ---- the rules no table of the OLT's states row by row: plain tag operations ---- */
/* for frames with any VLANs and `tags` tags (vid: the outer one's, PLAT_ANY every) */
static struct plat_vrule *rule_any(struct plan_room *r, u32 tags, u16 vid)
{
	const struct plat_tag_is any = { PLAT_ANY, PLAT_ANY, PLAT_ANY8, PLAT_ANY8 };
	struct plat_vrule *v = plan_take(r, r->rule, &r->nrule, PLAN_RULES, sizeof *v);
	if (v) {
		v->tags = tags;
		v->is[0] = v->is[1] = any;
		v->is[0].vid = vid;
	}
	return v;
}

enum tag_op { TAG_ADD = 1, TAG_REPLACE, TAG_REPLACE_VID, TAG_STRIP };
static void rules_op(struct plan_room *r, enum tag_op op, u16 tci, u32 tags)
{
	struct plat_vrule *v = rule_any(r, tags, PLAT_ANY);
	if (!v)
		return;
	v->pop = op != TAG_ADD && tags ? 1 : 0;
	if (op == TAG_STRIP)
		return;
	v->push = 1;
	v->put[0] = (struct plat_tag_put){ .vid = tci & 0x0fffu, .tpid = 0x8100u, .pcp = (u8)(tci >> 13) };
	if (op == TAG_REPLACE_VID && tags)
		v->put[0].pcp_from = v->put[0].de_from = PLAT_FROM_OUTER;
}

/* ME 78 (G.988 9.3.12), the rows of the owner's in front of it on the router's port (omcid_me_vlan.c m78_merge) */
static void sets_78(struct plan_room *r, struct omci_ctx *ctx, struct mib *mib, const struct me *me, plat_key *up, plat_key *down)
{
	static struct omcid_ev_prog p;
	const u8 us = me->data[0], ds = me->data[3];
	const u16 tci = get_be16(me->data + 1);
	u8 rows[OMCID_EV_OWN_MAX][16];
	u16 drop[OMCID_INTENT_TR_MAX];
	u32 n = 0, ndrop = 0, lan, held = 0;
	int rc = 0;
	p.nus = p.nds = 0;
	if (omcid_me78_merged(me->instance, &held, &rc) && rc == 0 &&
	    omcid_place_me78_rows(mib, me->instance, rows, OMCID_EV_OWN_MAX, &n, &lan, drop, &ndrop) && omcid_ev_prog_rows(ctx, (const u8 (*)[16])rows, n, &p) != 0)
		r->p.unsaid |= PLAT_UNSAID_VLAN;
	for (u32 d = 0; d < 2; d++) {
		struct plat_vset *s = (d ? ds : us) || (d ? p.nds : p.nus) || ndrop ? set_open(r, mib, d, 78, me->instance) : NULL;
		bool all = false;
		if (!s)
			continue;
		for (u32 i = 0; i < ndrop; i++) {
			for (u32 t = 1; t <= 2; t++) {
				struct plat_vrule *v = rule_any(r, t, drop[i]);
				if (v)
					v->drop = true;
			}
			all = all || (!d && us && (tci & 0x0fffu) == drop[i]);
		}
		for (u32 t = 0; all && t <= 2; t++) {
			struct plat_vrule *v = rule_any(r, t, PLAT_ANY);
			if (v)
				v->drop = true;
		}
		prog_put(r, &p, d, 0x8100u, 0x8100u);
		if (!d && us) {                                 /* 1: the tag instead of the frame's own, 2: in front of it */
			rules_op(r, TAG_ADD, tci, 0);
			rules_op(r, us == 1 ? TAG_REPLACE : TAG_ADD, tci, 1);
		}
		for (u32 t = 0; d && ds && t <= 2; t++)         /* the outer tag off */
			rules_op(r, TAG_STRIP, 0, t);
		*(d ? down : up) = set_close(r, s);
	}
}

/* the TV's tag controls (G.988 9.3.27 attributes 5 and 16, as the module runs them): joins up, a multicast GEM port's frames down */
static plat_key set_tv(struct plan_room *r, const struct mib *mib, bool down, u16 sub, u8 ctrl, u16 tci)
{
	static const u8 op[2][8] = { { 0, TAG_ADD, TAG_REPLACE, TAG_REPLACE_VID, [OMCID_MC_US_STRIP] = TAG_STRIP },
				     { 0, TAG_STRIP, TAG_ADD, TAG_REPLACE, TAG_REPLACE_VID, TAG_ADD, TAG_REPLACE, TAG_REPLACE_VID } };
	struct plat_vset *s;
	if (ctrl >= 8 || !op[down][ctrl] || !(s = set_open(r, mib, down, 310, sub)))
		return PLAT_NO_KEY;
	for (u32 t = 0; t <= 2; t++)
		rules_op(r, op[down][ctrl], tci, t);
	return set_close(r, s);
}

static void tv(struct plan_room *r, struct mib *mib, struct plat_end *e)
{
	const struct omcid_pl_map *map = omcid_place_map();
	for (struct me *m = mib_me_next(mib, 310, NULL); m; m = mib_me_next(mib, 310, m)) {
		const struct omci_msc_inst *in = omci_mcast_msc(m->instance);
		if (!in || !in->bound || !in->tags || in->rc != 0)
			continue;                               /* only the router's port's holds the pair (omcid_me_mcast.c msc_update) */
		e->vup_join = set_tv(r, mib, false, m->instance, in->us_ctrl, in->us_tci);
		e->vdown_tv = set_tv(r, mib, true, m->instance, in->ds_ctrl, in->ds_tci);
		if (mib_me_find(mib, 65282, in->n ? get_be16(in->pkg[0] + 10) : get_be16(m->data + MSC_D_MOP)))
			r->p.unsaid |= PLAT_UNSAID_TV;
		return;
	}
	if (map->compiled && map->mib_gen == mib->gen && map->tv_nosub && map->tv_placed)
		e->vdown_tv = set_tv(r, mib, true, map->tv_sub, map->tv_ds_ctrl, map->tv_ds_tci);
}

/* the VLAN operation (class << 16 | ME) on a place, 0 none: by a ME 171's association type and pointer, or on the ME 47 `port` */
static u32 vlan_op(struct mib *mib, u8 assoc, u16 ptr, const struct me *port)
{
	for (struct me *m = mib_me_next(mib, 171, NULL); m; m = mib_me_next(mib, 171, m)) {
		u16 p = get_be16(m->data + 24), v;
		if (m->data[0] == 10 && !mib_me_find(mib, 329, p) && omcid_place_veip_fallback(mib, m->instance, p, &v))
			p = v;
		if ((m->data[0] == assoc && p == ptr) || (port && m->data[0] == 0 && p == port->instance))
			return 171u << 16 | m->instance;
	}
	for (struct me *m = mib_me_next(mib, 78, NULL); m; m = mib_me_next(mib, 78, m)) {
		const u8 t = m->data[4];                        /* (types 0, 10 and 11 name the point by the ME's own number) */
		if ((port && t == 3 && get_be16(m->data + 5) == port->instance) ||
		    (m->instance == ptr && ((assoc == 2 && (t == 0 || t == 10)) || (assoc == 10 && t == 11))))
			return 78u << 16 | m->instance;
	}
	return 0;
}

static void sets_of(struct plan_room *r, struct omci_ctx *ctx, struct mib *mib, u32 op, plat_key *up, plat_key *down)
{
	struct me *m = op ? mib_me_find(mib, (u16)(op >> 16), (u16)op) : NULL;
	*up = *down = PLAT_NO_KEY;
	for (u32 i = 0; op && i < r->p.nvset; i++)              /* made already, for another GEM port of the place */
		if ((u32)r->vset[i].key == op)
			*(plat_key_kind(r->vset[i].key) == PLAT_K_VUP ? up : down) = r->vset[i].key;
	if (*up || *down)
		return;
	if (m && m->class_id == 171)
		sets_171(r, ctx, mib, m, up, down);
	else if (m)
		sets_78(r, ctx, mib, m, up, down);
}

/* ---- a port's filters (the ME 84 of its number) ---- */
static void filters(struct omci_ctx *ctx, struct mib *mib, const struct me *port, struct plat_filter *up, struct plat_filter *down)
{
	const struct me *f = mib_me_find(mib, 84, port->instance);
	const u8 tp = port->data[3];
	struct plat_filter w = { .untagged = true, .tagged = PLAT_TAGGED_ALL };
	bool zero = false;
	u8 fl;
	*up = *down = w;
	if (!f || !f->data[25] || f->data[25] > 12)             /* no entries: no filter, as the vendor's program has it */
		return;
	w.mask = omcid_tf_op_mask(f->data[24], omcid_omcc_bit(), &fl);
	w.untagged = (fl & 4u) != 0;
	w.tagged = fl & 0x40u ? PLAT_TAGGED_NONE : fl & 0x80u ? PLAT_TAGGED_ALL : fl & 0x20u ? PLAT_TAGGED_LISTED : PLAT_TAGGED_UNLISTED;
	for (; w.n < f->data[25]; w.n++) {
		w.tci[w.n] = get_be16(f->data + 2 * w.n);
		zero = zero || !w.tci[w.n];
	}
	if (!zero && w.n < 12 && (tp == 3 || tp == 5 || tp == 6) && omci_olt_vendor_is(ctx, KB_VENDOR_ALCL) && !omcid_place_joined(mib, port->instance))
		w.tci[w.n++] = 0;                               /* an ALCL OLT's list takes VLAN 0 as well (omcid_me_vlan.c vtfd_update) */
	up->untagged = down->untagged = w.untagged;
	if (fl & 8u)
		*up = w;
	if (fl & 0x10u)
		*down = w;
}

/* ---- what may leave through a port: ME 79 and ME 49 of its number (G.988 9.3.9, 9.3.7) ---- */
static struct plat_mac *mac_put(struct plan_room *r, const u8 *addr, bool source, bool drop, u32 *n)
{
	struct plat_mac *m = plan_take(r, r->mac, &r->nmac, PLAN_MACS, sizeof *m);
	if (m) {
		memcpy(m->addr, addr, 6);
		m->source = source;
		m->drop = drop;
		(*n)++;
	}
	return m;
}

static void leaving(struct plan_room *r, struct omci_ctx *ctx, struct mib *mib, const struct me *port, u16 *drop, u32 *n, const struct plat_mac **mac)
{
	static const u8 bc[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	const struct me *pre = mib_me_find(mib, 79, port->instance);
	struct me *tab = mib_me_find(mib, 49, port->instance);
	static u8 rows[256 * 8];
	u8 own[6];
	u32 size = 0;
	*mac = r->mac + r->nmac;
	for (u32 i = 0; pre && i < 10; i++)
		if (pre->data[i])
			*drop |= (u16)(1u << i);
	if (port->data[3] == 4) {                               /* the module's own: ARP, and what is for its address (omcid_me_bridge.c) */
		if (!*drop)
			*drop = 0x3ffu & ~PLAT_P_ARP;
		if (omcid_iphost_netdev_mac(own) == 0)
			(void)mac_put(r, own, false, false, n);
		(void)mac_put(r, bc, false, false, n);
	}
	if (!tab)
		return;
	if (tab->cls->tbl->copy(ctx, mib, tab, 1, rows, sizeof rows, &size) != OMCI_MR_OK)
		r->p.unsaid |= PLAT_UNSAID_MAC;
	for (u32 i = 0; i + 8 <= size; i += 8)                  /* {number, bit 0 drop, bit 1 source, address} */
		(void)mac_put(r, rows + i + 2, (rows[i + 1] & 2u) != 0, rows[i + 1] & 1u, n);
}

/* ---- queues, T-CONTs, limits, GEM ports ---- */
static plat_key tcont_of(struct plan_room *r, struct mib *mib, const struct me *q)
{
	struct me *t = mib_me_find(mib, 262, get_be16(q->data + 9)), *sc = mib_me_find(mib, 278, get_be16(q->data + 13));
	struct plat_tcont *c;
	plat_key k;
	if (!t)
		return PLAT_NO_KEY;
	k = key_of(r, mib, PLAT_K_TCONT, 262, t->instance, 0);
	for (u32 i = 0; i < r->p.ntcont; i++)
		if (r->tcont[i].key == k)
			return k;
	c = plan_take(r, r->tcont, &r->p.ntcont, PLAN_TCONTS, sizeof *c);
	if (!c)
		return PLAT_NO_KEY;
	c->key = k;
	c->alloc_id = get_be16(t->data);
	if (c->alloc_id == 0xffu)
		c->alloc_id = 0xffffu;                          /* (0x00ff is an older way to say: none) */
	c->weighted = (sc ? sc->data[4] : t->data[3]) == 2;
	return k;
}

static plat_key queue_of(struct plan_room *r, struct omci_ctx *ctx, struct mib *mib, u16 inst)
{
	const u32 unit = OMCID_PQ_SCALE_OWN, most = OMCID_PQ_LONG * 512u;
	struct me *q = mib_me_find(mib, 277, inst);
	struct omci_pq_params p;
	struct plat_queue *o;
	u32 b[4];
	plat_key k;
	if (!q)
		return PLAT_NO_KEY;
	k = key_of(r, mib, PLAT_K_QUEUE, 277, inst, 0);
	for (u32 i = 0; i < r->p.nqueue; i++)
		if (r->queue[i].key == k)
			return k;
	o = plan_take(r, r->queue, &r->p.nqueue, PLAN_QUEUES, sizeof *o);
	if (!o)
		return PLAT_NO_KEY;
	o->key = k;
	if (inst & 0x8000u)
		o->tcont = tcont_of(r, mib, q);
	o->prio = get_be16(q->data + 11);
	o->weight = q->data[15];
	omcid_pq_params_now(ctx, q, &p);
	b[0] = p.green_min * unit;
	b[1] = p.green_max * unit;
	b[2] = p.yellow_min * unit;
	b[3] = p.yellow_max * unit;
	for (u32 i = 0; i < 4; i++)
		if (p.longer && b[i] < most)
			b[i] = MIN(2 * b[i], most);
	o->green = (struct plat_shed){ b[0], b[1], (u16)(p.prob_green * 16u) };
	o->yellow = (struct plat_shed){ b[2], b[3], (u16)(p.prob_yellow * 16u) };
	o->average = p.avg_coef;
	if (p.early && !p.prob_green && b[0] == b[1]) {         /* omcid_qos.h, AN UPLOAD QUEUE DROPS EARLY */
		o->green.from = MIN(OMCID_PQ_EARLY_FROM * 512u, b[1] / 5u * 2u);
		o->green.chance = OMCID_PQ_EARLY_PROB;
		o->average = OMCID_PQ_EARLY_AVG;
	}
	return k;
}

static struct plat_limit limit_of(struct mib *mib, u16 inst)
{
	const struct me *t = mib_me_find(mib, 280, inst);
	const u64 x = omcid_td_unit_now()->kbit ? 125u : 1u, all = 0xffffffffu;
	struct plat_limit l = { 0 };
	if (t) {
		l.rate = (u32)MIN(get_be32(t->data) * x, all);
		l.peak = (u32)MIN(get_be32(t->data + 4) * x, all);
		l.burst = get_be32(t->data + 8);
		l.peak_burst = get_be32(t->data + 12);
	}
	return l;
}

/* another GEM port id in the same ME 268 is another GEM port */
static plat_key gem_key(struct plan_room *r, const struct mib *mib, const struct me *ctp)
{
	return key_of(r, mib, PLAT_K_GEM, 268, ctp->instance, get_be16(ctp->data));
}

static void gems(struct plan_room *r, struct omci_ctx *ctx, struct mib *mib)
{
	for (struct me *c = mib_me_next(mib, 268, NULL); c; c = mib_me_next(mib, 268, c)) {
		struct plat_gem *g = plan_take(r, r->gem, &r->p.ngem, PLAN_GEMS, sizeof *g);
		u16 q = 0;
		if (!g)
			return;
		g->key = gem_key(r, mib, c);
		g->id = get_be16(c->data);
		g->up = (c->data[4] & 1u) != 0;
		g->down = (c->data[4] & 2u) != 0;
		g->key_ring = c->data[15];
		if (g->up && omcid_gemctp_us_queue(ctx, mib, c, false, &q) > OMCID_USQ_DOWN)
			g->queue_up = queue_of(r, ctx, mib, q);
		if (g->up && omcid_traffic_management_opt(ctx) != 0)
			g->lup = limit_of(mib, get_be16(c->data + 7));
		if (g->down) {
			g->queue_down = queue_of(r, ctx, mib, get_be16(c->data + 10));
			g->ldown = limit_of(mib, get_be16(c->data + 13));
		}
		for (struct me *m = mib_me_next(mib, 281, NULL); m; m = mib_me_next(mib, 281, m))
			g->multicast = g->multicast || get_be16(m->data) == c->instance;
	}
}

/* ---- bridges, services, ends ---- */
static const struct me *bridge_me(struct mib *mib, const struct me *port) { return mib_me_find(mib, 45, get_be16(port->data)); }
static plat_key bridge_key(struct plan_room *r, const struct mib *mib, const struct me *b)
{
	return b ? key_of(r, mib, PLAT_K_BRIDGE, 45, b->instance, 0) : PLAT_NO_KEY;
}
static u16 mac_limit(const struct me *port, const struct me *b) { return port->data[23] ? port->data[23] : b ? b->data[12] : 0; }

/* the VLAN rules of a port towards the OLT stand behind it, on each of its GEM ports; the first service that names the GEM port says them */
static struct plat_gem *gem_with_rules(struct plan_room *r, struct omci_ctx *ctx, struct mib *mib, plat_key k, u32 op)
{
	for (u32 i = 0; i < r->p.ngem; i++)
		if (r->gem[i].key == k) {
			if (op && !r->gem[i].vup)
				sets_of(r, ctx, mib, op, &r->gem[i].vup, &r->gem[i].vdown);
			return &r->gem[i];
		}
	return NULL;
}

static void service(struct plan_room *r, struct omci_ctx *ctx, struct mib *mib, const struct me *port)
{
	const u8 tp = port->data[3];                            /* 3 a priority mapper, 5 a GEM port, 6 a multicast one */
	const u16 ptr = get_be16(port->data + 4), gem_cls = tp == 6 ? 281 : 266;
	const struct me *b = bridge_me(mib, port), *pm = tp == 3 ? mib_me_find(mib, 130, ptr) : NULL;
	const u32 op = vlan_op(mib, tp == 3 ? 1 : tp, ptr, port);
	struct plat_service *s = plan_take(r, r->svc, &r->p.nsvc, PLAN_SVCS, sizeof *s);
	if (!s)
		return;
	s->key = key_of(r, mib, PLAT_K_SERVICE, 47, port->instance, (u32)tp << 16 | ptr);
	s->bridge = bridge_key(r, mib, b);
	filters(ctx, mib, port, &s->fup, &s->fdown);
	leaving(r, ctx, mib, port, &s->drop, &s->nmac, &s->mac);
	s->learn = b && b->data[1] && tp != 6;
	s->mac_limit = mac_limit(port, b);
	s->gem_down = r->gkey + r->ngkey;
	if (pm && !pm->data[18]) {
		s->by_dscp = true;
		dscp_map(s->dscp_prio, pm->data + 19);
	} else if (pm) {
		s->untagged_prio = pm->data[43] & 7u;
	}
	for (u32 i = 0; i < 8; i++) {
		const u16 iw = tp != 3 ? ptr : pm ? get_be16(pm->data + 2 + 2 * i) : 0xffffu;
		const struct me *w = iw == 0xffffu ? NULL : mib_me_find(mib, gem_cls, iw), *c = w ? mib_me_find(mib, 268, get_be16(w->data)) : NULL;
		const plat_key k = c ? gem_key(r, mib, c) : PLAT_NO_KEY;
		const struct plat_gem *g = c ? gem_with_rules(r, ctx, mib, k, op ? op : vlan_op(mib, tp == 6 ? 6 : 5, iw, NULL)) : NULL;
		bool have = false;
		if (!g)
			continue;
		if (g->up)
			s->gem_up[i] = k;
		for (u32 j = 0; j < s->ngem_down; j++)
			have = have || s->gem_down[j] == k;
		if (g->down && !have) {
			plat_key *d = plan_take(r, r->gkey, &r->ngkey, PLAN_KEYS, sizeof *d);
			if (!d)
				return;
			*d = k;
			s->ngem_down++;
		}
	}
}

static void end_put(struct plan_room *r, struct omci_ctx *ctx, struct mib *mib, enum plat_kind kind, const struct me *port)
{
	struct plat_end *e = plan_take(r, r->end, &r->p.nend, PLAN_ENDS, sizeof *e);
	const struct me *b = port ? bridge_me(mib, port) : NULL;
	u32 op = 0;
	if (!e)
		return;
	e->key = key_of(r, mib, kind, port ? 47 : 0, port ? port->instance : 0, 0);
	e->fup.untagged = e->fdown.untagged = true;
	if (!port)
		return;
	e->bridge = bridge_key(r, mib, b);
	filters(ctx, mib, port, &e->fup, &e->fdown);
	leaving(r, ctx, mib, port, &e->drop, &e->nmac, &e->mac);
	e->learn = b && b->data[1];
	e->mac_limit = mac_limit(port, b);
	if (kind == PLAT_K_ROUTER)
		op = omcid_place_router_table(mib);             /* the placement's: several tables of the OLT's may name the router's port */
	if (!op)
		op = vlan_op(mib, kind == PLAT_K_SELF ? 3 : port->data[3] == 11 ? 10 : 2, get_be16(port->data + 4), port);
	sets_of(r, ctx, mib, op, &e->vup, &e->vdown);
	if (kind == PLAT_K_ROUTER)
		tv(r, mib, e);
}

void plan_build(struct plan_room *r, struct omci_ctx *ctx, struct mib *mib)
{
	struct me *m, *router = NULL;
	plan_room_start(r);
	g_now.n = 0;
	r->p.number = ++g_plans;
	for (m = mib_me_next(mib, 47, NULL); m && !router; m = mib_me_next(mib, 47, m))
		if ((m->data[3] == 1 || m->data[3] == 11) && omcid_place_lan_owner(ctx, m->instance))
			router = m;
	end_put(r, ctx, mib, PLAT_K_ROUTER, router);
	for (m = mib_me_next(mib, 47, NULL); m; m = mib_me_next(mib, 47, m))
		if (m->data[3] == 4)
			end_put(r, ctx, mib, PLAT_K_SELF, m);
	end_put(r, ctx, mib, PLAT_K_MANAGEMENT, NULL);
	gems(r, ctx, mib);
	for (m = mib_me_next(mib, 47, NULL); m; m = mib_me_next(mib, 47, m))
		if (m->data[3] == 3 || m->data[3] == 5 || m->data[3] == 6)
			service(r, ctx, mib, m);
	r->nvid = omcid_place_own_tables(mib, r->vid, PLAN_VIDS);
	for (m = mib_me_next(mib, 45, NULL); m; m = mib_me_next(mib, 45, m)) {
		struct plat_bridge *b = plan_take(r, r->bridge, &r->p.nbridge, PLAN_BRIDGES, sizeof *b);
		if (!b)
			break;
		b->key = bridge_key(r, mib, m);
		b->flood_unknown = !m->data[11];
		b->aging_s = get_be32(m->data + 13) ? get_be32(m->data + 13) : 300u;
		b->own = r->vid;
		b->nown = r->nvid;
	}
	if ((m = mib_me_next(mib, 272, NULL)) != NULL)
		r->p.gem_payload_max = get_be16(m->data);
	g_was = g_now;
}
