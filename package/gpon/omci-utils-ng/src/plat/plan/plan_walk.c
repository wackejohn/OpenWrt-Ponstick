/* SPDX-License-Identifier: GPL-2.0-only */
/* plan_walk.c — plat_plan_apply for a platform that sets its hardware up object by object: which object, in which order, and what is said of it
 * (plat_plan.h, plan_walk). PURE */
#include "plat_plan.h"
#include <stdio.h>
#include <string.h>

/* what others refer to comes first. Taken away in the other direction */
static const u8 ORDER[] = { PLAT_K_TCONT, PLAT_K_QUEUE, PLAT_K_VUP, PLAT_K_VDOWN, PLAT_K_GEM, PLAT_K_BRIDGE, PLAT_K_SERVICE, PLAT_K_ROUTER, PLAT_K_SELF,
			    PLAT_K_MANAGEMENT };
#define KINDS ARRAY_LEN(ORDER)

static struct {
	const struct plan_ops *op;
	void *hw;
	const struct plat_plan *now, *was;
	const plat_key *unsure; u32 nunsure;
	struct plat_outcome *o; u32 n;                          /* the first `nnow` are the objects of `now`, in its order */
	u32 nnow;
	u8 touched[PLAN_OBJECTS];                               /* in which round, 1 or 2; 0: it was let be */
} W;

/* what an object refers to: the first of the two numbers cannot be missing. (A service lives without one of its GEM ports, an end without its
 * rules for joins and for TV.) */
static u32 refers(plat_key key, const void *obj, u32 *must, plat_key k[8 + PLAN_KEYS])
{
	const struct plat_end *e = obj;
	const struct plat_gem *g = obj;
	const struct plat_service *s = obj;
	u32 n = 0;
	switch (plat_key_kind(key)) {
	case PLAT_K_ROUTER: case PLAT_K_SELF: case PLAT_K_MANAGEMENT:
		k[n++] = e->bridge; k[n++] = e->vup; k[n++] = e->vdown;
		*must = n;
		k[n++] = e->vup_join; k[n++] = e->vdown_tv;
		return n;
	case PLAT_K_GEM:
		k[n++] = g->vup; k[n++] = g->vdown; k[n++] = g->queue_up; k[n++] = g->queue_down;
		break;
	case PLAT_K_QUEUE:
		k[n++] = ((const struct plat_queue *)obj)->tcont;
		break;
	case PLAT_K_SERVICE:
		k[n++] = s->bridge;
		*must = n;
		for (u32 i = 0; i < 8; i++)
			k[n++] = s->gem_up[i];
		for (u32 i = 0; i < s->ngem_down && n < 8 + PLAN_KEYS; i++)
			k[n++] = s->gem_down[i];
		return n;
	default:
		break;
	}
	*must = n;
	return n;
}

static bool unsure(plat_key key)
{
	for (u32 i = 0; i < W.nunsure; i++)
		if (W.unsure[i] == key)
			return true;
	return false;
}

static void without(struct plat_outcome *x, const char *how, const struct plat_outcome *what)
{
	char t[PLAN_KEY_TEXT];
	if (what && !x->text[0])
		snprintf(x->text, sizeof x->text, "%s %s", how, plan_key_text(what->key, t));
}

/* an object of `now`, in round 1 or 2 */
static void one(u32 i, u32 round)
{
	static plat_key k[8 + PLAN_KEYS];
	struct plat_outcome *x = &W.o[i];
	const plat_key key = x->key;
	const void *now = plan_find(W.now, key), *was = W.was ? plan_find(W.was, key) : NULL;
	const bool again = round == 2 && x->state == PLAT_IN_FORCE;      /* it is there as `now` has it, and what it refers to came later */
	bool maybe = round == 1 && unsure(key), there = again || (round == 1 && was), moved = false;
	const bool had = there || maybe;
	const struct plat_outcome *bad = NULL, *less = NULL;    /* what it cannot be without, and what it is without */
	u32 must, n = refers(key, now, &must, k);
	int rc;
	for (u32 r = 0; r < n; r++)
		for (u32 j = 0; k[r] != PLAT_NO_KEY && j < W.nnow; j++)
			if (W.o[j].key == k[r]) {
				moved |= W.touched[j] == round;
				if (W.o[j].state != PLAT_IN_FORCE && !(r < must ? bad : less))
					*(r < must ? &bad : &less) = &W.o[j];
			}
	if (round == 2 && !(again && moved) && !(x->state == PLAT_REFUSED && x->why == PLAT_FULL))
		return;
	if (again) {
		was = now;
		x->text[0] = 0;
	} else {
		*x = (struct plat_outcome){ .key = key, .paused = round == 2 && x->paused };
	}
	if (!bad && there && !maybe && !moved && plan_same(key, was, now)) {
		without(x, "without", less);
		return;
	}
	W.touched[i] = (u8)round;
	if (bad) {
		rc = bad->why;
		without(x, "not without", bad);
	} else if (there && !maybe && W.op->change) {
		rc = W.op->change(W.hw, key, now, was, x);
	} else {
		if (there || maybe) {
			x->paused = true;
			if (W.op->remove(W.hw, key, was) != 0) {
				x->state = PLAT_NOT_KNOWN;
				x->why = PLAT_FAILED;
				return;
			}
			there = maybe = false;
		}
		rc = W.op->add(W.hw, key, now, x);
	}
	/* a refusal says that nothing of it is there, of its earlier form neither */
	if ((rc == PLAT_CANNOT || rc == PLAT_FULL) && (there || maybe) && W.op->remove(W.hw, key, was) != 0)
		rc = PLAT_FAILED;
	x->state = rc == 0 ? PLAT_IN_FORCE : rc == PLAT_CANNOT || rc == PLAT_FULL ? PLAT_REFUSED : PLAT_NOT_KNOWN;
	x->why = (s8)(rc == 0 || rc == PLAT_CANNOT || rc == PLAT_FULL ? rc : PLAT_FAILED);
	x->paused |= x->state == PLAT_NOT_KNOWN;                /* nobody can say that its frames went on */
	if (x->state == PLAT_IN_FORCE)
		without(x, "without", less);
	if (x->state == PLAT_REFUSED && !had)                   /* it was not there and is not: nothing changed for what refers to it */
		W.touched[i] = 0;
}

static void away(plat_key key, const void *was)
{
	const bool gone = W.op->remove(W.hw, key, was) == 0;
	W.o[W.n++] = (struct plat_outcome){ .key = key, .state = gone ? PLAT_IN_FORCE : PLAT_NOT_KNOWN, .why = gone ? PLAT_OK : PLAT_FAILED };
}

int plan_walk(const struct plan_ops *op, void *hw, const struct plat_plan *now, const struct plat_plan *was, const plat_key *uns, u32 nuns,
	      struct plat_outcome *o, u32 *n)
{
	plat_key key;
	const void *obj;
	u32 want = nuns;
	memset(&W, 0, sizeof W);
	W.op = op;
	W.hw = hw;
	W.now = now;
	W.was = was;
	W.unsure = uns;
	W.nunsure = nuns;
	W.o = o;
	while (plan_object(now, W.nnow, &key))
		W.nnow++;
	for (u32 i = 0; was && plan_object(was, i, &key); i++)
		want++;
	if (W.nnow > PLAN_OBJECTS || W.nnow + want > *n)
		return PLAT_FAILED;
	if (!was) {
		const int rc = op->clear(hw);
		if (rc != 0)
			return rc;
	}
	for (u32 i = 0; plan_object(now, i, &key); i++)
		o[W.n++] = (struct plat_outcome){ .key = key, .state = PLAT_NOT_KNOWN, .why = PLAT_FAILED };
	for (u32 round = 1; round <= 2; round++) {
		for (u32 k = 0; k < KINDS; k++)
			for (u32 i = 0; i < W.nnow; i++)
				if (plat_key_kind(o[i].key) == ORDER[k])
					one(i, round);
		if (round == 2)
			break;
		/* the old goes behind the new. What found no room is tried once more then: something may have gone, or become smaller */
		for (u32 k = KINDS; k-- > 0; ) {
			for (u32 i = 0; was && (obj = plan_object(was, i, &key)) != NULL; i++)
				if (plat_key_kind(key) == ORDER[k] && !plan_find(now, key))
					away(key, obj);
			for (u32 i = 0; i < nuns; i++)
				if (plat_key_kind(uns[i]) == ORDER[k] && !plan_find(now, uns[i]) && !(was && plan_find(was, uns[i])))
					away(uns[i], NULL);
		}
	}
	*n = W.n;
	return 0;
}
