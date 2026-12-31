/* SPDX-License-Identifier: GPL-2.0-only */
/* soft_apply.c — see soft_apply.h. plan_walk calls for each object; a chip would write its tables there, this one only counts, and takes the
 * plan over when the walk is done */
#include "soft_apply.h"
#include <string.h>

bool soft_bad(struct soft_hw *h, plat_key key, enum soft_bad what, u32 times)
{
	if (h->nbad >= ARRAY_LEN(h->bad))
		return false;
	h->bad[h->nbad].key = key;
	h->bad[h->nbad].what = what;
	h->bad[h->nbad++].times = times;
	return true;
}

/* how the object behaves in this call; SOFT_BAD_N: well */
static enum soft_bad behaves(const struct soft_hw *h, plat_key key)
{
	for (u32 i = 0; i < h->nbad; i++)
		if (h->bad[i].key == key && h->bad[i].times)
			return h->bad[i].what;
	return SOFT_BAD_N;
}
static void behaved(struct soft_hw *h, plat_key key)
{
	for (u32 i = 0; i < h->nbad; i++)
		if (h->bad[i].key == key && h->bad[i].times) {
			h->bad[i].times--;
			return;
		}
}

static int clear(void *hw)
{
	plan_room_start(&((struct soft_hw *)hw)->room);
	return 0;
}
static int add(void *hw, plat_key key, const void *obj, struct plat_outcome *x)
{
	struct soft_hw *h = hw;
	const enum soft_bad b = behaves(h, key);
	(void)obj; (void)x;
	h->set += b > SOFT_FAIL;
	return b == SOFT_REFUSE ? PLAT_CANNOT : b == SOFT_FULL ? PLAT_FULL : b == SOFT_FAIL ? PLAT_FAILED : 0;
}
static int change(void *hw, plat_key key, const void *obj, const void *was, struct plat_outcome *x)
{
	return plan_same(key, obj, was) ? 0 : add(hw, key, obj, x);     /* (what an object refers to is looked up at every frame) */
}
static int take_away(void *hw, plat_key key, const void *was)
{
	struct soft_hw *h = hw;
	(void)was;
	if (plan_find(h->now, key))                             /* it comes again at once, or was refused */
		return 0;
	h->gone++;
	return behaves(h, key) == SOFT_FAIL ? PLAT_FAILED : 0;
}

int soft_apply(struct soft_hw *h, const struct plat_plan *now, const struct plat_plan *was, const plat_key *unsure, u32 nunsure,
	       struct plat_outcome *o, u32 *n)
{
	static const struct plan_ops ops = { clear, add, change, take_away };
	static struct plan_room next;
	static struct plat_outcome r[4 * PLAN_OBJECTS];
	const void *obj;
	plat_key key;
	u32 all = ARRAY_LEN(r), force = 0, m = 0;
	int rc;
	h->kept = h->set = h->gone = 0;
	h->now = now;
	if (behaves(h, PLAT_NO_KEY) != SOFT_BAD_N) {
		behaved(h, PLAT_NO_KEY);
		return -5;
	}
	for (u32 i = 0; was && (obj = plan_object(was, i, &key)) != NULL; i++) {
		const void *mine = plan_find(&h->room.p, key);
		h->wrong += !mine || !plan_same(key, mine, obj);
	}
	rc = plan_walk(&ops, h, now, was, unsure, nunsure, r, &all);
	if (rc != 0 || !plan_copy(&next, now))
		return rc ? rc : -7;
	for (u32 i = 0; i < all; i++) {
		const enum soft_bad b = behaves(h, r[i].key);
		if (plan_find(now, r[i].key)) {
			if (r[i].state == PLAT_IN_FORCE)
				force++;
			else
				plan_drop(&next, r[i].key);
		}
		r[i].paused |= b == SOFT_PAUSE;
		behaved(h, r[i].key);
		if (b != SOFT_SILENT && m < *n)
			o[m++] = r[i];
		if (b == SOFT_TWICE && m < *n) {
			o[m] = r[i];
			o[m].state = PLAT_REFUSED;
			o[m++].why = PLAT_FULL;
		}
	}
	h->kept = force - h->set;
	(void)plan_copy(&h->room, &next.p);
	*n = m;
	return 0;
}
