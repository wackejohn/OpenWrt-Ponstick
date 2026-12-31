/* SPDX-License-Identifier: GPL-2.0-only */
/* plan_hand.c — the hand-over (plat_plan.h). Two things are kept apart: the plan omcid wants, and what the hardware is KNOWN to have. The
 * second is made of outcomes alone: what a platform did not say to be in force is not in it. PURE */
#include "plan_feed.h"
#include "str/str.h"

#define AGAIN_MS 10000u

static struct {
	bool any;                                               /* a plan was handed over */
	bool cut;                                               /* the line has outgrown a plan: `want` is the last whole one */
	struct plan_room want;                                  /* the last one */
	bool known;                                             /* false: nothing is known of the hardware */
	struct plan_room force;                                 /* what is in force: objects of `want` */
	plat_key unsure[2 * PLAN_OBJECTS]; u32 nunsure;         /* something of them may be there */
	struct plat_outcome was[PLAN_OBJECTS]; u32 nwas;        /* what became of each object of `want`, in the plan's order */
	u64 again_ms;
	plat_key stranger;
} H;

/* every key once: the plan's objects first, in its order, then what was in force, then what was unsure */
static plat_key g_key[4 * PLAN_OBJECTS];
static struct plat_outcome g_res[4 * PLAN_OBJECTS];
static u32 g_n;

static void ask(plat_key k)
{
	memset(&g_res[g_n], 0, sizeof g_res[0]);
	g_res[g_n].key = k;
	g_res[g_n].state = PLAT_NOT_KNOWN;
	g_res[g_n].why = PLAT_FAILED;
	g_key[g_n++] = k;
}

/* the platform's answers, each to its key */
static void answers(const struct plat_outcome *o, u32 n, u32 nwant)
{
	static bool seen[4 * PLAN_OBJECTS];
	memset(seen, 0, sizeof seen);
	for (u32 i = 0, at = 0; i < n; i++) {
		u32 k = 0;
		struct plat_outcome *r, t;
		while (k < g_n && g_key[(at + k) % g_n] != o[i].key)   /* (a platform goes through the plan in some order: the next is near) */
			k++;
		if (k == g_n) {
			H.stranger = o[i].key;
			continue;
		}
		at = (at + k) % g_n;
		r = &g_res[at];
		memset(&t, 0, sizeof t);
		t.key = o[i].key;
		t.state = o[i].state;
		t.why = o[i].why;
		t.paused = o[i].paused;
		(void)strlcpy(t.text, o[i].text, sizeof t.text);
		/* what contradicts itself says nothing */
		if (!(t.state == PLAT_IN_FORCE && t.why == PLAT_OK) &&
		    !(t.state == PLAT_REFUSED && at < nwant && (t.why == PLAT_CANNOT || t.why == PLAT_FULL))) {
			t.state = PLAT_NOT_KNOWN;
			t.why = PLAT_FAILED;
		}
		if (seen[at] && (r->state != t.state || r->why != t.why || r->paused != t.paused || strcmp(r->text, t.text))) {
			t.state = PLAT_NOT_KNOWN;
			t.why = PLAT_FAILED;
			t.paused = t.paused || r->paused;
			t.text[0] = 0;
		}
		*r = t;
		seen[at] = true;
	}
}

static bool hand(struct plat *p)
{
	static struct plat_outcome out[4 * PLAN_OBJECTS];
	static struct plan_room had;
	static plat_key maybe[2 * PLAN_OBJECTS];
	const u32 nmaybe = H.known ? H.nunsure : 0;
	const bool known = H.known;
	u32 n = ARRAY_LEN(out), nwant;
	bool changed;
	plat_key k;
	int rc;
	memcpy(maybe, H.unsure, sizeof maybe);
	(void)plan_copy(&had, &H.force.p);
	g_n = 0;
	for (u32 i = 0; plan_object(&H.want.p, i, &k); i++)
		ask(k);
	nwant = g_n;
	for (u32 i = 0; known && plan_object(&had.p, i, &k); i++)
		if (!plan_find(&H.want.p, k))
			ask(k);
	for (u32 i = 0; i < nmaybe; i++)
		if (!plan_find(&H.want.p, maybe[i]))            /* (what is unsure is not in force) */
			ask(maybe[i]);
	rc = plat_plan_apply(p, &H.want.p, known ? &had.p : NULL, maybe, nmaybe, out, &n);
	if (rc == 0)
		answers(out, MIN(n, ARRAY_LEN(out)), nwant);
	for (u32 i = 0; rc == PLAT_CANNOT && i < g_n; i++) {
		g_res[i].state = i < nwant ? PLAT_REFUSED : PLAT_IN_FORCE;      /* (in force, for what is to be gone: nothing is left of it) */
		g_res[i].why = i < nwant ? PLAT_CANNOT : PLAT_OK;
	}
	/* what is known from here on */
	H.known = rc == 0 || rc == PLAT_CANNOT;
	H.nunsure = 0;
	(void)plan_copy(&H.force, &H.want.p);
	for (u32 i = 0; i < g_n; i++) {
		if (g_res[i].state == PLAT_IN_FORCE)
			continue;
		if (i < nwant)
			plan_drop(&H.force, g_key[i]);
		if (g_res[i].state == PLAT_NOT_KNOWN && H.nunsure < ARRAY_LEN(H.unsure))
			H.unsure[H.nunsure++] = g_key[i];
		else if (g_res[i].state == PLAT_NOT_KNOWN)
			H.known = false;                        /* too many to keep: all of it anew */
	}
	changed = nwant != H.nwas || memcmp(H.was, g_res, nwant * sizeof g_res[0]);
	memcpy(H.was, g_res, nwant * sizeof g_res[0]);
	H.nwas = nwant;
	return changed;
}

bool plan_hand(struct plat *p, const struct plat_plan *now, bool placed, u64 now_ms)
{
	const bool cut = now->unsaid & PLAT_UNSAID_ROOM, was_cut = H.cut;
	bool changed;
	H.cut = cut;
	if (cut)
		return !was_cut;
	if (H.any && plan_equal(now, &H.want.p) && !(placed && (H.nunsure || !H.known)))
		return was_cut;
	H.any = true;
	(void)plan_copy(&H.want, now);
	changed = hand(p) || was_cut;
	H.again_ms = H.nunsure || !H.known ? now_ms + AGAIN_MS : 0;
	return changed;
}

bool plan_hand_again(struct plat *p, u64 now_ms, u64 *due)
{
	bool changed = false;
	if (H.again_ms && now_ms >= H.again_ms) {
		H.again_ms = 0;
		changed = hand(p);
	}
	*due = H.again_ms;
	return changed;
}

bool plan_cut(void) { return H.cut; }

const struct plat_outcome *plan_outcome(plat_key key)
{
	for (u32 i = 0; key != PLAT_NO_KEY && i < H.nwas; i++)
		if (H.was[i].key == key)
			return &H.was[i];
	return NULL;
}

const struct plat_outcome *plan_odd(u32 i)
{
	for (u32 k = 0; k < H.nwas; k++)
		if (H.was[k].state != PLAT_IN_FORCE && !i--)
			return &H.was[k];
	return NULL;
}

bool plan_stranger(plat_key *key) { *key = H.stranger; return H.stranger != PLAT_NO_KEY; }

/* ---- a service, for a reader ---- */
static bool g_no_joins;
void plan_joins(int answer) { g_no_joins = answer == PLAT_CANNOT; }

static const struct plat_outcome *odd(plat_key k)
{
	const struct plat_outcome *o = plan_outcome(k);
	return o && o->state != PLAT_IN_FORCE ? o : NULL;
}

/* a GEM port with all it needs */
static const struct plat_outcome *gem_odd(const struct plat_gem *g)
{
	const struct plat_queue *q = plan_find(&H.want.p, g->queue_up);
	const plat_key needs[] = { g->key, g->vup, g->vdown, g->queue_up, g->queue_down, q ? q->tcont : PLAT_NO_KEY };
	const struct plat_outcome *o = NULL;
	for (u32 i = 0; i < ARRAY_LEN(needs) && !o; i++)
		o = odd(needs[i]);
	return o;
}

int plan_service(u16 me47, const char **code, char *why, u32 cap)
{
	static const char *const codes[] = { "chip_cannot", "chip_full", "chip_failed" };
	static const char *const texts[] = { "the module's chip cannot do it", "the module's chip has no room for it", "the module's chip failed to do it" };
	static const char *const kinds[PLAT_K_N] = { [PLAT_K_ROUTER] = "the router's port", [PLAT_K_BRIDGE] = "its bridge", [PLAT_K_SERVICE] = "the service",
						     [PLAT_K_TCONT] = "T-CONT", [PLAT_K_QUEUE] = "queue", [PLAT_K_VUP] = "the VLAN rules towards the OLT",
						     [PLAT_K_VDOWN] = "the VLAN rules from the OLT" };
	const struct plat_service *s = NULL;
	const struct plat_outcome *o = NULL, *bad = NULL;
	char what[64] = "";
	u32 good = 0, tv = 0, w;
	for (u32 i = 0; i < H.want.p.nsvc && !s; i++)
		if ((u32)H.want.p.svc[i].key == (47u << 16 | me47))
			s = &H.want.p.svc[i];
	if (!s && H.cut) {
		*code = codes[1];
		snprintf(why, cap, "%s: the line is larger than the module's plan of it can be", texts[1]);
		return 2;
	}
	if (!s)
		return 0;
	o = odd(s->key);
	if (!o)
		o = odd(s->bridge);
	for (u32 i = 0; i < H.want.p.nend && !o; i++) {
		const struct plat_end *e = &H.want.p.end[i];
		const plat_key needs[] = { e->key, e->vup, e->vdown };
		for (u32 k = 0; k < ARRAY_LEN(needs) && !o && e->bridge == s->bridge && plat_key_kind(e->key) == PLAT_K_ROUTER; k++)
			o = odd(needs[k]);
	}
	if (o)
		snprintf(what, sizeof what, "%s", kinds[plat_key_kind(o->key)]);
	for (u32 i = 0; i < 8 + s->ngem_down && !o; i++) {
		const struct plat_gem *g = plan_find(&H.want.p, i < 8 ? s->gem_up[i] : s->gem_down[i - 8]);
		const struct plat_outcome *b = g ? gem_odd(g) : NULL;
		good += g && !b;
		tv += g && !b && g->multicast;
		if (b && !bad) {
			bad = b;
			snprintf(what, sizeof what, b->key == g->key ? "GEM port %u" : "GEM port %u, %s", g->id, kinds[plat_key_kind(b->key)]);
		}
	}
	for (u32 i = 0; i < H.want.p.nend && !o && !bad && tv; i++) {
		const struct plat_end *e = &H.want.p.end[i];
		if (e->bridge != s->bridge || plat_key_kind(e->key) != PLAT_K_ROUTER || !(bad = odd(e->vdown_tv) ? odd(e->vdown_tv) : odd(e->vup_join)))
			continue;
		good -= tv;
		snprintf(what, sizeof what, "the VLAN rules of the TV's frames");
	}
	if (!o && !bad && tv && g_no_joins) {
		*code = codes[0];
		snprintf(why, cap, "%s: the router's requests for channels cannot be taken, so no channel reaches it", texts[0]);
		return good > tv ? 1 : 2;
	}
	if (!o && !bad)
		return 0;
	if (!o)
		o = bad;
	w = o->why == PLAT_CANNOT ? 0 : o->why == PLAT_FULL ? 1 : 2;
	*code = codes[w];
	snprintf(why, cap, "%s: %s%s%s%s", texts[w], what, o->text[0] ? " (" : "", o->text, o->text[0] ? ")" : "");
	return bad && good ? 1 : 2;
}
