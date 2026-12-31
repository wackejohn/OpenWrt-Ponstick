/* SPDX-License-Identifier: GPL-2.0-only */
/* plan_fold.c — the stages of plat_plan.h walked with a frame nobody has seen yet. Whenever a stage asks something about the frame that
 * the match does not settle, the walk takes the answer yes and writes it into the match; a second walk takes no. All walks of one
 * `in`, yes before no, are its flows in their order: a no needs no writing, the frames of the yes went to a flow before. PURE */
#include "plat_flow.h"
#include <string.h>

/* ---- the frame: tags put on so far, then the frame's own from number `pop` on ---- */
struct part { u8 from; u16 v; };                                /* enum plat_from, of the frame as it came */
enum { VID, TPID, PCP, DE, PARTS };
struct stag { struct part p[PARTS]; plat_key dscp; };
struct sframe { struct stag put[4]; u32 nput, pop; };

/* ---- the walk ---- */
#define ASKS 512u
struct no { u8 tag, part; u16 v; };                             /* answered no: tag 0, 1; 2 the Ethertype */
static struct {
	const struct plat_plan *p;
	struct flow_room *r;
	struct plat_flow *f;
	struct no no[ASKS]; u32 nno;
	u64 no_dscp;                                            /* these DSCPs of an IP frame: no */
	bool yes[ASKS]; u32 n, at;                              /* the answers of this walk */
	u8 stop;                                                /* PLAT_UF_*: the rest of the walk is void */
} W;

static bool ask(void)
{
	if (W.stop)
		return false;
	if (W.at == W.n) {
		if (W.n >= ASKS) {
			W.r->cut = true;
			return false;
		}
		W.yes[W.n++] = true;
	}
	return W.yes[W.at++];
}
static bool stop(u8 why)
{
	W.stop = W.stop ? W.stop : why;
	return false;
}

/* does the frame have more than k tags of its own (k 0 to 2) */
static bool has(u32 k)
{
	const u8 more = (u8)(0xfu & ~((2u << k) - 1u));
	u8 *t = &W.f->m.tags;
	if (!(*t & more) || !(*t & ~more))
		return (*t & more) != 0;
	*t = ask() ? *t & more : (u8)(*t & ~more);
	return (*t & more) != 0;
}

static bool said_no(u8 tag, u8 part, u16 v)
{
	for (u32 i = 0; i < W.nno; i++)
		if (W.no[i].tag == tag && W.no[i].part == part && W.no[i].v == v)
			return true;
	return false;
}
static bool say_no(u8 tag, u8 part, u16 v)
{
	if (W.nno < ASKS)
		W.no[W.nno++] = (struct no){ tag, part, v };
	return false;
}

/* a part of the frame's own tag k (0, 1) is v */
static bool own_is(u32 k, u32 part, u16 v)
{
	struct plat_tag_is *t = &W.f->m.is[k];
	u16 is = part == VID ? t->vid : part == TPID ? t->tpid : part == PCP ? t->pcp : t->de;
	if (is != (part <= TPID ? PLAT_ANY : PLAT_ANY8))
		return is == v;
	if (said_no((u8)k, (u8)part, v))
		return false;
	if (!ask())
		return say_no((u8)k, (u8)part, v);
	if (part == VID)
		t->vid = v;
	else if (part == TPID)
		t->tpid = v;
	else if (part == PCP)
		t->pcp = (u8)v;
	else
		t->de = (u8)v;
	return true;
}

/* the frame's own Ethertype is one of these */
static bool eth_in(const u16 *e, u32 n)
{
	struct plat_match *m = &W.f->m;
	u16 in[2], out[2];
	u32 ni = 0, no = 0;
	if (m->neth) {                                          /* of what the match lists already */
		for (u32 i = 0; i < m->neth; i++)
			if (e[0] == m->eth[i] || (n > 1 && e[1] == m->eth[i]))
				in[ni++] = m->eth[i];
			else
				out[no++] = m->eth[i];
		if (!ni || !no)
			return ni != 0;
		if (ask()) {
			m->eth[0] = in[0];
			m->eth[1] = 0;
			m->neth = 1;
			return true;
		}
		m->eth[0] = out[0];
		m->eth[1] = 0;
		m->neth = 1;
		return false;
	}
	for (u32 i = 0; i < n; i++)
		if (!said_no(2, 0, e[i]))
			in[ni++] = e[i];
	if (!ni)
		return false;
	if (!ask()) {
		for (u32 i = 0; i < ni; i++)
			(void)say_no(2, 0, in[i]);
		return false;
	}
	m->neth = ni;
	m->eth[0] = in[0];
	m->eth[1] = ni > 1 ? in[1] : 0;
	return true;
}

/* an IP frame with a DSCP of this set */
static bool dscp_in(u64 set)
{
	static const u16 ip[2] = { 0x0800, 0x86dd };
	struct plat_match *m = &W.f->m;
	u16 can[2] = { 0, 0 };
	u32 n = 0;
	if (m->dscp) {
		if (!(m->dscp & set) || !(m->dscp & ~set))
			return (m->dscp & set) != 0;
		m->dscp = ask() ? m->dscp & set : m->dscp & ~set;
		return (m->dscp & set) != 0;
	}
	set &= ~W.no_dscp;
	for (u32 i = 0; i < 2; i++)                             /* which of the two it can still be */
		if (m->neth ? m->eth[0] == ip[i] || (m->neth > 1 && m->eth[1] == ip[i]) : !said_no(2, 0, ip[i]))
			can[n++] = ip[i];
	if (!set || !n)
		return false;
	if (!ask()) {
		W.no_dscp |= set;
		return false;
	}
	m->neth = n;
	m->eth[0] = can[0];
	m->eth[1] = can[1];
	m->dscp = set;
	return true;
}

/* ---- what the stages ask of the frame as it stands ---- */
static bool exists(const struct sframe *f, u32 i)               /* tag i, from outside */
{
	const u32 k = f->pop + i - f->nput;
	return i < f->nput || (k < 3 ? has(k) : stop(PLAT_UF_THIRD));
}
static u32 tags_of(const struct sframe *f) { return !exists(f, 0) ? 0 : !exists(f, 1) ? 1 : 2; }

static const struct plat_vset *set_at(plat_key k)
{
	for (u32 i = 0; k != PLAT_NO_KEY && i < W.p->nvset; i++)
		if (W.p->vset[i].key == k)
			return &W.p->vset[i];
	return NULL;
}

static bool part_is(const struct sframe *f, u32 i, u32 part, u16 v)
{
	const u32 k = f->pop + i - f->nput;
	const struct part *s;
	if (i >= f->nput)
		return k < 2 ? own_is(k, part, v) : stop(PLAT_UF_THIRD);
	s = &f->put[i].p[part];
	if (s->from == PLAT_FROM_VALUE)
		return s->v == v;
	if (s->from != PLAT_FROM_DSCP)
		return own_is(s->from == PLAT_FROM_INNER, part, v);
	{                                                       /* the priority of a DSCP; of a frame that is not IP: 0 */
		const struct plat_vset *d = set_at(f->put[i].dscp);
		u64 set = 0;
		for (u32 q = 0; d && q < 64; q++)
			if ((d->dscp_prio[q] == v) != (v == 0))
				set |= 1ull << q;
		return dscp_in(set) != (v == 0);
	}
}

static bool named_tpid(u16 e)
{
	if (e == 0x8100u || e == 0x88a8u)
		return true;
	for (u32 i = 0; i < W.p->nvset; i++)
		for (u32 k = 0; k < W.p->vset[i].n; k++) {
			const struct plat_vrule *r = &W.p->vset[i].r[k];
			for (u32 t = 0; t < 2; t++)
				if ((t < r->tags && r->is[t].tpid == e) || (t < r->push && r->put[t].tpid_from == PLAT_FROM_VALUE && r->put[t].tpid == e))
					return true;
		}
	return false;
}

/* RULES: false = the frame ends */
static bool rules(plat_key key, struct sframe *f)
{
	const struct plat_vset *s = set_at(key);
	for (u32 k = 0; s && k < s->n && !W.stop; k++) {
		const struct plat_vrule *r = &s->r[k];
		struct sframe o = { .nput = r->push, .pop = f->pop };
		bool fits = tags_of(f) == r->tags;
		for (u32 t = 0; t < r->tags && fits; t++) {
			const struct plat_tag_is *is = &r->is[t];
			fits = (is->vid == PLAT_ANY || part_is(f, t, VID, is->vid)) && (is->tpid == PLAT_ANY || part_is(f, t, TPID, is->tpid)) &&
			       (is->pcp == PLAT_ANY8 || part_is(f, t, PCP, is->pcp)) && (is->de == PLAT_ANY8 || part_is(f, t, DE, is->de));
		}
		if (fits && r->neth) {
			if (named_tpid(r->eth[0]) || (r->neth > 1 && named_tpid(r->eth[1])))
				return stop(PLAT_UF_MASK);
			fits = !(r->tags == 2 && exists(f, 2)) && eth_in(r->eth, r->neth);   /* behind a third tag stands a TPID */
		}
		if (!fits || W.stop)
			continue;
		if (r->drop)
			return false;
		for (u32 t = 0; t < r->push; t++) {
			const struct plat_tag_put *w = &r->put[t];
			const u8 from[PARTS] = { w->vid_from, w->tpid_from, w->pcp_from, w->de_from };
			const u16 v[PARTS] = { w->vid, w->tpid, w->pcp, w->de };
			for (u32 q = 0; q < PARTS; q++) {
				const u32 i = from[q] == PLAT_FROM_INNER, own = f->pop + i - f->nput;
				o.put[t].p[q] = (struct part){ from[q], v[q] };
				if (from[q] == PLAT_FROM_DSCP) {        /* (behind three tags the frame shows no IP) */
					if (r->tags == 2 && exists(f, 2))
						o.put[t].p[q] = (struct part){ PLAT_FROM_VALUE, 0 };
					o.put[t].dscp = key;
				} else if (from[q] != PLAT_FROM_VALUE && i < f->nput) {
					o.put[t].p[q] = f->put[i].p[q];
					if (q == PCP)
						o.put[t].dscp = f->put[i].dscp;
				} else if (from[q] != PLAT_FROM_VALUE) {
					if (own > 1)
						return stop(PLAT_UF_THIRD);
					o.put[t].p[q] = (struct part){ own ? PLAT_FROM_INNER : PLAT_FROM_OUTER, 0 };
				}
			}
		}
		o.pop += r->pop > f->nput ? r->pop - f->nput : 0;
		for (u32 t = r->pop; t < f->nput; t++) {
			if (o.nput == ARRAY_LEN(o.put))
				return stop(PLAT_UF_THIRD);
			o.put[o.nput++] = f->put[t];
		}
		*f = o;
		return true;
	}
	return true;
}

/* FILTER */
static bool passes(const struct plat_filter *w, const struct sframe *f)
{
	const u16 vid = w->mask & 0x0fffu, pcp = w->mask >> 13, de = w->mask >> 12 & 1u;
	if (w->untagged && w->tagged == PLAT_TAGGED_ALL)
		return true;
	if (!w->untagged && w->tagged == PLAT_TAGGED_NONE)
		return false;
	if (!exists(f, 0))
		return !W.stop && w->untagged;
	if (w->tagged <= PLAT_TAGGED_NONE)
		return w->tagged == PLAT_TAGGED_ALL;
	if ((vid && vid != 0x0fffu) || (pcp && pcp != 7u))
		return stop(PLAT_UF_MASK);
	for (u32 i = 0; i < w->n && !W.stop; i++)
		if ((!vid || part_is(f, 0, VID, w->tci[i] & 0x0fffu)) && (!pcp || part_is(f, 0, PCP, w->tci[i] >> 13)) &&
		    (!de || part_is(f, 0, DE, w->tci[i] >> 12 & 1u)))
			return w->tagged == PLAT_TAGGED_LISTED;
	return w->tagged == PLAT_TAGGED_UNLISTED;
}

/* the mapper: the GEM port of the frame's priority. The port of most priorities is asked for last: that is, not at all */
static plat_key mapper(const struct plat_service *v, const struct sframe *f)
{
	const u8 un = v->untagged_prio & 7u;
	u32 best = 0, votes = 0;
	for (u32 i = 0; i < 8; i++) {
		u32 n = 0;
		for (u32 k = 0; k < 8; k++)
			n += v->gem_up[k] == v->gem_up[i];
		if (n > votes) {
			votes = n;
			best = i;
		}
	}
	if (votes == 8)
		return v->gem_up[0];
	if (exists(f, 0)) {
		for (u32 i = 0; i < 8; i++)
			if (v->gem_up[i] != v->gem_up[best] && part_is(f, 0, PCP, (u16)i))
				return v->gem_up[i];
		return v->gem_up[best];
	}
	for (u32 i = 0; v->by_dscp && i < 8; i++) {
		u64 set = 0;
		for (u32 q = 0; q < 64; q++)
			if (v->dscp_prio[q] == i)
				set |= 1ull << q;
		if (v->gem_up[i] != v->gem_up[un] && set && dscp_in(set))
			return v->gem_up[i];
	}
	return v->gem_up[un];
}

/* ---- the flow's outputs ---- */
static struct plat_flow_at at_of(plat_key port, plat_key bridge, const struct sframe *f)
{
	struct plat_flow_at a;
	memset(&a, 0, sizeof a);                                /* (compared as bytes) */
	a.port = port;
	a.bridge = bridge;
	for (u32 i = 0; i < W.p->nbridge; i++)
		for (u32 k = 0; W.p->bridge[i].key == bridge && k < W.p->bridge[i].nown && !a.table; k++)
			if (exists(f, 0) && part_is(f, 0, VID, W.p->bridge[i].own[k]))
				a.table = W.p->bridge[i].own[k];
	return a;
}

static void out(plat_key to, struct plat_flow_at at, const struct sframe *f, plat_key queue, bool leaving, bool groups)
{
	struct plat_flow_out *o;
	if (W.stop)
		return;
	if (W.r->nout == ARRAY_LEN(W.r->out)) {
		W.r->cut = true;
		return;
	}
	o = &W.r->out[W.r->nout++];
	memset(o, 0, sizeof *o);
	o->to = to;
	o->at = at;
	o->pop = (u8)f->pop;
	o->push = f->nput;
	for (u32 i = 0; i < f->nput; i++) {
		const struct part *s = f->put[i].p;
		o->put[i].t.vid_from = s[VID].from;
		o->put[i].t.tpid_from = s[TPID].from;
		o->put[i].t.pcp_from = s[PCP].from;
		o->put[i].t.de_from = s[DE].from;
		o->put[i].t.vid = s[VID].v;
		o->put[i].t.tpid = s[TPID].v;
		o->put[i].t.pcp = (u8)s[PCP].v;
		o->put[i].t.de = (u8)s[DE].v;
		o->put[i].dscp = s[PCP].from == PLAT_FROM_DSCP ? f->put[i].dscp : PLAT_NO_KEY;
	}
	o->queue = queue;
	o->leaving = leaving;
	o->groups = groups;
	W.f->nout++;
}

static void learn(struct plat_flow_at at)
{
	if (W.stop)
		return;
	if (W.r->nlearn == ARRAY_LEN(W.r->learn)) {
		W.r->cut = true;
		return;
	}
	W.r->learn[W.r->nlearn++] = at;
	W.f->nlearn++;
}

static void to_end(const struct plat_end *e, const struct plat_gem *g, struct sframe f)
{
	struct plat_flow_at at;
	if (!passes(&e->fdown, &f))
		return;
	at = at_of(e->key, e->bridge, &f);
	if (rules(g && g->multicast && e->vdown_tv != PLAT_NO_KEY ? e->vdown_tv : e->vdown, &f))
		out(e->key, at, &f, g ? g->queue_down : PLAT_NO_KEY, e->drop || e->nmac, g && g->multicast);
}

static const struct plat_gem *gem_at(plat_key k)
{
	for (u32 i = 0; k != PLAT_NO_KEY && i < W.p->ngem; i++)
		if (W.p->gem[i].key == k)
			return &W.p->gem[i];
	return NULL;
}

static void to_service(const struct plat_service *v, struct sframe f)
{
	const struct plat_gem *g;
	struct plat_flow_at at;
	if (!passes(&v->fup, &f))
		return;
	at = at_of(v->key, v->bridge, &f);
	g = gem_at(mapper(v, &f));
	if (g && g->up && rules(g->vup, &f))
		out(g->key, at, &f, g->queue_up, v->drop || v->nmac, false);
}

static void walk_up(const struct plat_end *e, bool join)
{
	struct sframe f = { 0 };
	if (e->bridge == PLAT_NO_KEY || !rules(join ? e->vup_join : e->vup, &f) || !passes(&e->fup, &f))
		return;
	for (u32 i = 0; i < W.p->nend; i++)
		if (W.p->end[i].bridge == e->bridge && &W.p->end[i] != e)
			to_end(&W.p->end[i], NULL, f);
	for (u32 i = 0; i < W.p->nsvc; i++)
		if (W.p->svc[i].bridge == e->bridge)
			to_service(&W.p->svc[i], f);
	if (e->learn && W.f->nout)
		learn(at_of(e->key, e->bridge, &f));
}

static void walk_down(const struct plat_gem *g)
{
	struct sframe f = { 0 };
	if (!rules(g->vdown, &f))
		return;
	for (u32 i = 0; i < W.p->nsvc; i++) {
		const struct plat_service *v = &W.p->svc[i];
		const u32 before = W.f->nout;
		for (u32 k = 0; k < v->ngem_down; k++) {
			if (v->gem_down[k] != g->key)
				continue;
			if (v->bridge != PLAT_NO_KEY && passes(&v->fdown, &f))
				for (u32 q = 0; q < W.p->nend; q++)
					if (W.p->end[q].bridge == v->bridge)
						to_end(&W.p->end[q], g, f);
			break;
		}
		if (v->learn && !g->multicast && W.f->nout > before)
			learn(at_of(v->key, v->bridge, &f));
	}
}

static bool needs_table(const struct plat_flow *f)
{
	for (u32 i = 0; i < f->nout; i++) {
		for (u32 k = 0; k < i; k++)
			if (f->out[k].at.bridge == f->out[i].at.bridge)
				return true;
		for (u32 k = 0; k < W.p->nbridge; k++)
			if (W.p->bridge[k].key == f->out[i].at.bridge && !W.p->bridge[k].flood_unknown)
				return true;
	}
	return false;
}

/* every walk of one `in` */
static void fold_in(plat_key in, bool join, const struct plat_end *e, const struct plat_gem *g)
{
	const struct plat_tag_is any = { PLAT_ANY, PLAT_ANY, PLAT_ANY8, PLAT_ANY8 };
	for (W.n = 0; !W.r->cut; ) {
		const u32 nout = W.r->nout, nlearn = W.r->nlearn;
		if (W.r->n == FLOWS_MAX) {
			W.r->cut = true;
			return;
		}
		W.f = &W.r->f[W.r->n++];
		memset(W.f, 0, sizeof *W.f);
		W.f->in = in;
		W.f->join = join;
		W.f->m.tags = 0xf;
		W.f->m.is[0] = W.f->m.is[1] = any;
		W.f->out = W.r->out + nout;
		W.f->learn = W.r->learn + nlearn;
		W.nno = W.at = 0;
		W.no_dscp = 0;
		W.stop = 0;
		if (e)
			walk_up(e, join);
		else
			walk_down(g);
		if (W.stop) {
			W.f->unfolded = W.stop;
			W.f->nout = W.f->nlearn = 0;
			W.r->nout = nout;
			W.r->nlearn = nlearn;
		}
		W.f->needs_table = needs_table(W.f);
		for (W.n = W.at; W.n && !W.yes[W.n - 1]; W.n--)   /* the last yes becomes a no */
			;
		if (!W.n)
			return;
		W.yes[W.n - 1] = false;
	}
}

void flows_fold(struct flow_room *r, const struct plat_plan *p, bool down)
{
	r->n = r->nout = r->nlearn = 0;
	r->cut = false;
	W.p = p;
	W.r = r;
	for (u32 i = 0; !down && i < p->nend; i++) {
		if (p->end[i].vup_join != PLAT_NO_KEY)
			fold_in(p->end[i].key, true, &p->end[i], NULL);
		if (p->end[i].bridge != PLAT_NO_KEY)
			fold_in(p->end[i].key, false, &p->end[i], NULL);
	}
	for (u32 i = 0; down && i < p->ngem; i++)
		if (p->gem[i].down)
			fold_in(p->gem[i].key, false, NULL, &p->gem[i]);
}

/* ---- the same list, shorter ---- */
static bool same_result(const struct plat_flow *a, const struct plat_flow *b)
{
	return a->unfolded == b->unfolded && a->nout == b->nout && a->nlearn == b->nlearn && (!a->nout || !memcmp(a->out, b->out, a->nout * sizeof *a->out)) &&
	       (!a->nlearn || !memcmp(a->learn, b->learn, a->nlearn * sizeof *a->learn));
}

static bool meet16(u16 a, u16 b, u16 any) { return a == any || b == any || a == b; }
static bool in16(u16 a, u16 b, u16 any) { return b == any || a == b; }

/* can one frame fit both · does every frame of a fit b */
static bool relate(const struct plat_match *a, const struct plat_match *b, bool inside)
{
	bool (*const one)(u16, u16, u16) = inside ? in16 : meet16;
	bool eth = !a->neth || !b->neth, ok = inside ? !(a->tags & ~b->tags) : (a->tags & b->tags) != 0;
	for (u32 i = 0; i < 2; i++)
		ok = ok && one(a->is[i].vid, b->is[i].vid, PLAT_ANY) && one(a->is[i].tpid, b->is[i].tpid, PLAT_ANY) &&
		     one(a->is[i].pcp, b->is[i].pcp, PLAT_ANY8) && one(a->is[i].de, b->is[i].de, PLAT_ANY8);
	if (inside) {
		eth = !b->neth || a->neth;
		for (u32 i = 0; b->neth && i < a->neth; i++)
			eth = eth && (a->eth[i] == b->eth[0] || (b->neth > 1 && a->eth[i] == b->eth[1]));
		return ok && eth && (!b->dscp || (a->dscp && !(a->dscp & ~b->dscp)));
	}
	for (u32 i = 0; i < a->neth; i++)
		eth = eth || a->eth[i] == b->eth[0] || (b->neth > 1 && a->eth[i] == b->eth[1]);
	return ok && eth && (!a->dscp || !b->dscp || (a->dscp & b->dscp));
}

/* two flows that differ in the set of tag numbers or of DSCPs alone are one */
static bool join(struct plat_match *a, const struct plat_match *b)
{
	struct plat_match x = *a, y = *b;
	x.tags = y.tags = 0;
	if (!memcmp(&x, &y, sizeof x)) {
		a->tags |= b->tags;
		return true;
	}
	x = *a;
	y = *b;
	if (!x.dscp || !y.dscp)
		return false;
	x.dscp = y.dscp = 0;
	if (memcmp(&x, &y, sizeof x))
		return false;
	a->dscp |= b->dscp;
	return true;
}

void flows_merge(struct flow_room *r)
{
	const struct plat_flow none = { 0 };
	for (bool again = true; again; ) {
		u32 w = 0;
		again = false;
		for (u32 i = 0; i < r->n; i++) {
			struct plat_flow *f = &r->f[i];
			bool gone = false, met = false;
			for (u32 k = 0; k < w && !gone; k++)            /* never reached: a flow before takes all its frames */
				gone = r->f[k].in == f->in && r->f[k].join == f->join && relate(&f->m, &r->f[k].m, true);
			for (u32 k = i + 1; k < r->n && !gone && !met; k++)   /* the first flow behind that could take one does the same with all */
				if (r->f[k].in == f->in && r->f[k].join == f->join && relate(&f->m, &r->f[k].m, false)) {
					met = true;
					gone = same_result(f, &r->f[k]) && relate(&f->m, &r->f[k].m, true);
				}
			gone = gone || (!met && same_result(f, &none));   /* no flow fits: the frame ends */
			for (u32 k = w; k-- > 0 && !gone; ) {           /* one before it, and none in between that shares a frame with it */
				if (r->f[k].in != f->in || r->f[k].join != f->join)
					break;
				gone = same_result(&r->f[k], f) && join(&r->f[k].m, &f->m);
				if (!gone && relate(&f->m, &r->f[k].m, false))
					break;
			}
			again = again || gone;
			if (!gone)
				r->f[w++] = *f;
		}
		r->n = w;
	}
}
