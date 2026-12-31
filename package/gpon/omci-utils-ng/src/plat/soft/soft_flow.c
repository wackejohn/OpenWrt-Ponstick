/* SPDX-License-Identifier: GPL-2.0-only */
/* soft_flow.c — the second forwarder: plat_flow.h's text in C. One look at the frame as it came, then each output. It shares with soft.c
 * what a frame is (soft_frame.h) and nothing of what is done with one */
#include "soft_frame.h"
#include "../plan/plat_flow.h"
#include <string.h>

static bool fits(const struct plat_plan *p, const struct plat_match *m, const struct frame *f)
{
	const u32 n = frame_tags(p, f), eth = get_be16(f->b + 12 + 4 * n);
	const bool third = n == 2 && f->len >= 26 && frame_is_tag(p, eth);
	u8 dscp;
	if (!(m->tags >> (third ? 3 : n) & 1u))
		return false;
	for (u32 i = 0; i < n; i++) {
		const u16 c = frame_tci(f, i);
		const struct plat_tag_is *t = &m->is[i];
		if ((t->vid != PLAT_ANY && t->vid != (c & 0x0fffu)) || (t->tpid != PLAT_ANY && t->tpid != get_be16(f->b + 12 + 4 * i)) ||
		    (t->pcp != PLAT_ANY8 && t->pcp != c >> 13) || (t->de != PLAT_ANY8 && t->de != (c >> 12 & 1u)))
			return false;
	}
	if (m->neth && m->eth[0] != eth && (m->neth < 2 || m->eth[1] != eth))
		return false;
	return !m->dscp || (frame_dscp(p, f, &dscp) && (m->dscp >> dscp & 1u));
}

/* the output's edit, from the frame as it came */
static bool edit(const struct plat_plan *p, const struct plat_flow_out *o, const struct frame *in, struct frame *f)
{
	u8 dscp = 0, *w = f->b + 12;
	const bool ip = frame_dscp(p, in, &dscp);
	if (in->len + 4 * o->push > SOFT_FRAME)
		return false;
	memcpy(f->b, in->b, 12);
	for (u32 i = 0; i < o->push; i++, w += 4) {
		const struct plat_tag_put *t = &o->put[i].t;
#define OF(from) (in->b + ((from) == PLAT_FROM_INNER ? 16 : 12))
		u32 tpid = t->tpid_from ? get_be16(OF(t->tpid_from)) : t->tpid, vid = t->vid_from ? get_be16(OF(t->vid_from) + 2) & 0x0fffu : t->vid;
		u32 pcp = t->pcp_from ? OF(t->pcp_from)[2] >> 5 : t->pcp, de = t->de_from ? OF(t->de_from)[2] >> 4 & 1u : t->de;
#undef OF
		if (t->pcp_from == PLAT_FROM_DSCP) {
			pcp = 0;
			for (u32 k = 0; ip && k < p->nvset; k++)
				if (p->vset[k].key == o->put[i].dscp)
					pcp = p->vset[k].dscp_prio[dscp];
		}
		set_be16(w, tpid);
		set_be16(w + 2, pcp << 13 | de << 12 | vid);
	}
	memcpy(w, in->b + 12 + 4 * o->pop, in->len - 12 - 4u * o->pop);
	f->len = in->len + 4 * o->push - 4u * o->pop;
	return true;
}

/* ---- the address table ---- */
static const struct plat_bridge *bridge_of(const struct plat_plan *p, plat_key k)
{
	for (u32 i = 0; i < p->nbridge; i++)
		if (p->bridge[i].key == k)
			return &p->bridge[i];
	return NULL;
}

static bool goes(struct soft *s, const struct plat_flow_out *o, const struct frame *f)
{
	const struct plat_bridge *b = bridge_of(s->p, o->at.bridge);
	static const u8 bc[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	const struct plat_mac *mac = NULL;
	u32 n = 0;
	u16 drop = 0;
	if ((f->b[0] & 1u) && memcmp(f->b, bc, 6) && o->groups) {
		bool watched = false;
		for (u32 i = 0; i < s->ngroup; i++)
			watched = watched || !memcmp(s->group[i], f->b, 6);
		if (!watched)
			return false;
	}
	if (!(f->b[0] & 1u)) {
		const struct soft_mac *m = mac_known(s, o->at.bridge, o->at.table, f->b);
		if (m ? m->port != o->at.port : !b || !b->flood_unknown)
			return false;
	}
	for (u32 i = 0; o->leaving && i < s->p->nend; i++)
		if (s->p->end[i].key == o->at.port) {
			drop = s->p->end[i].drop;
			mac = s->p->end[i].mac;
			n = s->p->end[i].nmac;
		}
	for (u32 i = 0; o->leaving && i < s->p->nsvc; i++)
		if (s->p->svc[i].key == o->at.port) {
			drop = s->p->svc[i].drop;
			mac = s->p->svc[i].mac;
			n = s->p->svc[i].nmac;
		}
	return !o->leaving || frame_leaves(s->p, drop, mac, n, f);
}

int soft_flow(struct soft *s, const struct flow_room *r, plat_key in, bool join, const u8 *eth, u32 len, soft_fn out, void *user)
{
	static struct frame f, g;
	static bool refused[ARRAY_LEN(((struct flow_room *)NULL)->learn)];
	bool own = false;
	int n = 0;
	if (!frame_take(&f, eth, len))
		return 0;
	mac_forget(s);
	if (plat_key_kind(in) == PLAT_K_ROUTER && frame_is_local(s, &f))
		for (u32 i = 0; i < s->p->nend; i++)
			if (plat_key_kind(s->p->end[i].key) == PLAT_K_MANAGEMENT) {
				out(user, &(struct soft_out){ .to = s->p->end[i].key, .eth = f.b, .len = f.len });
				return 1;
			}
	if (s->take_joins && !join && frame_is_join(s->p, &f)) {
		out(user, &(struct soft_out){ .to = in, .cpu = true, .eth = f.b, .len = f.len });
		return 1;
	}
	for (u32 i = 0; i < s->p->nend; i++)                    /* has the end rules of its own for joins */
		own = own || (join && s->p->end[i].key == in && s->p->end[i].vup_join != PLAT_NO_KEY);
	for (u32 i = 0; i < r->n; i++) {
		const struct plat_flow *w = &r->f[i];
		if (w->in != in || w->join != own || !fits(s->p, &w->m, &f))
			continue;
		if (w->unfolded)
			return -2;
		for (u32 k = 0; k < w->nlearn; k++)
			refused[k] = !mac_learn(s, w->learn[k].bridge, w->learn[k].table, w->learn[k].port, f.b + 6);
		for (u32 k = 0; k < w->nout; k++) {
			bool shut = false, open = false;
			for (u32 l = 0; l < w->nlearn; l++)
				if (w->learn[l].bridge == w->out[k].at.bridge)
					*(refused[l] ? &shut : &open) = true;
			if ((open || !shut) && goes(s, &w->out[k], &f) && edit(s->p, &w->out[k], &f, &g)) {
				out(user, &(struct soft_out){ .to = w->out[k].to, .queue = w->out[k].queue, .eth = g.b, .len = g.len });
				n++;
			}
		}
		return n;
	}
	return 0;
}
