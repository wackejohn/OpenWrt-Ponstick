/* SPDX-License-Identifier: GPL-2.0-only */
/* soft.c — plat_plan.h's stages, one after the other. The numbers in the comments are the text's */
#include "soft_frame.h"
#include "str/str.h"
#include <string.h>

struct run { struct soft *s; soft_fn out; void *user; int n; };

/* ---- RULES: false = the frame ends ---- */
static bool rules(const struct plat_plan *p, plat_key set, struct frame *f)
{
	const struct plat_vset *v = NULL;
	const u32 n = frame_tags(p, f);
	const u16 eth = get_be16(f->b + 12 + 4 * n);
	u8 head[8];
	for (u32 i = 0; set != PLAT_NO_KEY && i < p->nvset; i++)
		if (p->vset[i].key == set)
			v = &p->vset[i];
	for (u32 k = 0; v && k < v->n; k++) {
		const struct plat_vrule *r = &v->r[k];
		bool fits = r->tags == n && (!r->neth || r->eth[0] == eth || (r->neth > 1 && r->eth[1] == eth));
		for (u32 t = 0; t < n && fits; t++) {
			const struct plat_tag_is *is = &r->is[t];
			const u16 c = frame_tci(f, t);
			fits = (is->vid == PLAT_ANY || is->vid == (c & 0x0fffu)) && (is->tpid == PLAT_ANY || is->tpid == get_be16(f->b + 12 + 4 * t)) &&
			       (is->pcp == PLAT_ANY8 || is->pcp == c >> 13) && (is->de == PLAT_ANY8 || is->de == (c >> 12 & 1u));
		}
		if (!fits)
			continue;
		if (r->drop)
			return false;
		for (u32 t = 0; t < r->push; t++) {             /* from the frame as it came */
			const struct plat_tag_put *w = &r->put[t];
			const u8 *in = f->b + 12 + 4 * (n - 1);
			u16 vid = w->vid, tpid = w->tpid;
			u8 pcp = w->pcp, de = w->de, d;
#define COPY(from) (n && ((from) == PLAT_FROM_OUTER || (from) == PLAT_FROM_INNER))
#define TAG(from)  ((from) == PLAT_FROM_OUTER ? f->b + 12 : in)
			if (COPY(w->vid_from))
				vid = get_be16(TAG(w->vid_from) + 2) & 0x0fffu;
			if (COPY(w->tpid_from))
				tpid = get_be16(TAG(w->tpid_from));
			if (COPY(w->pcp_from))
				pcp = TAG(w->pcp_from)[2] >> 5;
			else if (w->pcp_from == PLAT_FROM_DSCP)
				pcp = frame_dscp(p, f, &d) ? v->dscp_prio[d] : 0;
			if (COPY(w->de_from))
				de = TAG(w->de_from)[2] >> 4 & 1u;
#undef COPY
#undef TAG
			head[4 * t] = (u8)(tpid >> 8);
			head[4 * t + 1] = (u8)tpid;
			head[4 * t + 2] = (u8)(pcp << 5 | de << 4 | vid >> 8);
			head[4 * t + 3] = (u8)vid;
		}
		if (f->len + 4 * r->push > SOFT_FRAME)
			return false;
		memmove(f->b + 12 + 4 * r->push, f->b + 12 + 4 * r->pop, f->len - 12 - 4u * r->pop);
		memcpy(f->b + 12, head, 4 * r->push);
		f->len = f->len + 4 * r->push - 4u * r->pop;
		return true;
	}
	return true;
}

/* ---- FILTER ---- */
static bool passes(const struct plat_plan *p, const struct plat_filter *w, const struct frame *f)
{
	bool listed = false;
	if (!frame_tags(p, f))
		return w->untagged;
	for (u32 i = 0; i < w->n; i++)
		listed = listed || (w->tci[i] & w->mask) == (frame_tci(f, 0) & w->mask);
	return w->tagged == PLAT_TAGGED_ALL || (w->tagged == PLAT_TAGGED_LISTED && listed) || (w->tagged == PLAT_TAGGED_UNLISTED && !listed);
}

/* ---- the bridge ---- */
static const struct plat_bridge *bridge_at(const struct plat_plan *p, plat_key k)
{
	for (u32 i = 0; k != PLAT_NO_KEY && i < p->nbridge; i++)
		if (p->bridge[i].key == k)
			return &p->bridge[i];
	return NULL;
}

/* LEARNING: the address table of the frame; 0 the shared one */
static u16 table_of(const struct plat_plan *p, const struct plat_bridge *b, const struct frame *f)
{
	const u16 v = frame_tags(p, f) ? frame_tci(f, 0) & 0x0fffu : 0;
	for (u32 i = 0; v && i < b->nown; i++)
		if (b->own[i] == v)
			return v;
	return 0;
}

/* stage 4: the port the frame goes to alone; true with PLAT_NO_KEY: to every other port. false: it ends */
static bool bridge(struct soft *s, const struct plat_bridge *b, plat_key from, bool mc_gem, const struct frame *f, plat_key *only)
{
	static const u8 bc[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	*only = PLAT_NO_KEY;
	if (!memcmp(f->b, bc, 6))
		return true;
	if (f->b[0] & 1u) {
		for (u32 i = 0; mc_gem && i < s->ngroup; i++)
			if (!memcmp(s->group[i], f->b, 6))
				return true;
		return !mc_gem;
	}
	{
		const struct soft_mac *m = mac_known(s, b->key, table_of(s->p, b, f), f->b);
		if (!m)
			return b->flood_unknown;
		*only = m->port;
		return m->port != from;
	}
}

/* ---- out ---- */
static void emit(struct run *r, struct soft_out o, const struct frame *f)
{
	o.eth = f->b;
	o.len = f->len;
	r->out(r->user, &o);
	r->n++;
}

static const struct plat_gem *gem_at(const struct plat_plan *p, plat_key k)
{
	for (u32 i = 0; k != PLAT_NO_KEY && i < p->ngem; i++)
		if (p->gem[i].key == k)
			return &p->gem[i];
	return NULL;
}

/* FROM THE OLT 5, 6 (and from another end) */
static void to_end(struct run *r, const struct plat_end *e, const struct plat_gem *g, const struct frame *in)
{
	struct frame f = *in;
	if (!passes(r->s->p, &e->fdown, &f) || !frame_leaves(r->s->p, e->drop, e->mac, e->nmac, &f))
		return;
	if (rules(r->s->p, g && g->multicast && e->vdown_tv != PLAT_NO_KEY ? e->vdown_tv : e->vdown, &f))
		emit(r, (struct soft_out){ .to = e->key, .queue = g ? g->queue_down : PLAT_NO_KEY }, &f);
}

/* TOWARDS THE OLT 5 to 7 */
static void to_service(struct run *r, const struct plat_service *v, const struct frame *in)
{
	const struct plat_plan *p = r->s->p;
	struct frame f = *in;
	const struct plat_gem *g;
	u8 prio = v->untagged_prio & 7u, d;
	if (!passes(p, &v->fup, &f) || !frame_leaves(p, v->drop, v->mac, v->nmac, &f))
		return;
	if (frame_tags(p, &f))
		prio = (u8)(frame_tci(&f, 0) >> 13);
	else if (v->by_dscp && frame_dscp(p, &f, &d))
		prio = v->dscp_prio[d];
	g = gem_at(p, v->gem_up[prio]);
	if (g && g->up && rules(p, g->vup, &f))
		emit(r, (struct soft_out){ .to = g->key, .prio = prio, .queue = g->queue_up }, &f);
}

int soft_up(struct soft *s, plat_key end, bool join, const u8 *eth, u32 len, soft_fn out, void *user)
{
	const struct plat_plan *p = s->p;
	struct run r = { s, out, user, 0 };
	const struct plat_end *e = NULL;
	const struct plat_bridge *b;
	struct frame f;
	plat_key only;
	for (u32 i = 0; i < p->nend; i++)
		if (p->end[i].key == end)
			e = &p->end[i];
	if (!e)
		return -1;
	if (!frame_take(&f, eth, len))
		return 0;
	mac_forget(s);
	for (u32 i = 0; plat_key_kind(e->key) == PLAT_K_ROUTER && frame_is_local(s, &f) && i < p->nend; i++)   /* 0 */
		if (plat_key_kind(p->end[i].key) == PLAT_K_MANAGEMENT) {
			emit(&r, (struct soft_out){ .to = p->end[i].key }, &f);
			return r.n;
		}
	if (s->take_joins && !join && frame_is_join(p, &f)) {         /* 1 */
		emit(&r, (struct soft_out){ .to = e->key, .cpu = true }, &f);
		return r.n;
	}
	if (!rules(p, join && e->vup_join != PLAT_NO_KEY ? e->vup_join : e->vup, &f) || !passes(p, &e->fup, &f) || !(b = bridge_at(p, e->bridge)))   /* 2, 3 */
		return 0;
	if (e->learn && !mac_learn(s, b->key, table_of(p, b, &f), e->key, f.b + 6))     /* 4 */
		return 0;
	if (!bridge(s, b, e->key, false, &f, &only))
		return 0;
	for (u32 i = 0; i < p->nend; i++)
		if (p->end[i].bridge == e->bridge && &p->end[i] != e && (only == PLAT_NO_KEY || only == p->end[i].key))
			to_end(&r, &p->end[i], NULL, &f);
	for (u32 i = 0; i < p->nsvc; i++)
		if (p->svc[i].bridge == e->bridge && (only == PLAT_NO_KEY || only == p->svc[i].key))
			to_service(&r, &p->svc[i], &f);
	return r.n;
}

int soft_down(struct soft *s, u16 id, bool join, const u8 *eth, u32 len, soft_fn out, void *user)
{
	const struct plat_plan *p = s->p;
	struct run r = { s, out, user, 0 };
	const struct plat_gem *g = NULL;
	struct frame f;
	for (u32 i = 0; i < p->ngem; i++)
		if (p->gem[i].id == id)
			g = &p->gem[i];
	if (!g || !g->down || !frame_take(&f, eth, len))              /* 1 */
		return 0;
	mac_forget(s);
	if (s->take_joins && !join && frame_is_join(p, &f)) {
		emit(&r, (struct soft_out){ .to = g->key, .cpu = true }, &f);
		return r.n;
	}
	if (!rules(p, g->vdown, &f))                            /* 2 */
		return 0;
	for (u32 i = 0; i < p->nsvc; i++) {                     /* 3 */
		const struct plat_service *v = &p->svc[i];
		const struct plat_bridge *b = bridge_at(p, v->bridge);
		plat_key only;
		bool lists = false;
		for (u32 k = 0; k < v->ngem_down; k++)
			lists = lists || v->gem_down[k] == g->key;
		if (!lists || !b || !passes(p, &v->fdown, &f))
			continue;
		if (v->learn && !g->multicast && !mac_learn(s, b->key, table_of(p, b, &f), v->key, f.b + 6))   /* 4 */
			continue;
		if (!bridge(s, b, v->key, g->multicast, &f, &only))
			continue;
		for (u32 k = 0; k < p->nend; k++)
			if (p->end[k].bridge == v->bridge && (only == PLAT_NO_KEY || only == p->end[k].key))
				to_end(&r, &p->end[k], g, &f);
	}
	return r.n;
}

u32 soft_join(struct soft *s, plat_key end, const u8 *eth, u32 len, u8 *out, u8 *tags)
{
	const struct plat_end *e = plan_find(s->p, end);
	struct frame f;
	if (!e || !frame_take(&f, eth, len) || !rules(s->p, e->vup_join != PLAT_NO_KEY ? e->vup_join : e->vup, &f))
		return 0;
	*tags = (u8)frame_tags(s->p, &f);
	memcpy(out, f.b, f.len);
	return f.len;
}

u32 soft_text(const struct plat_plan *p, const struct soft_out *o, char *buf, u32 cap)
{
	const u32 kind = plat_key_kind(o->to);
	const struct plat_gem *g = kind == PLAT_K_GEM ? gem_at(p, o->to) : NULL;
	strbuf s;
	sb_init(&s, buf, cap);
	if (o->cpu)
		sb_puts(&s, "cpu ");
	else if (kind == PLAT_K_GEM)
		sb_printf(&s, "out gem %u %u ", g ? g->id : 0u, o->prio);
	else
		sb_printf(&s, "out %s ", kind == PLAT_K_ROUTER ? "router" : kind == PLAT_K_SELF ? "self" : "management");
	if (!o->cpu && o->queue == PLAT_NO_KEY)
		sb_puts(&s, "- ");
	else if (!o->cpu)
		sb_printf(&s, "0x%04x ", (unsigned)(o->queue & 0xffffu));
	sb_puthex(&s, o->eth, o->len);
	return s.len;
}
