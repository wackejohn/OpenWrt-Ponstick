/* SPDX-License-Identifier: GPL-2.0-only */
/* plan_feed.c — WHEN a plan is made. An OLT sets a line up with hundreds of messages and waits for the answer to each, so omcid's receive queue
 * is empty after nearly every one: a plan for each would be hundreds of plans for one line. The two times below are the only place that
 * says how long the MIB has to be quiet. No answer to the OLT waits for any of it.
 * The loop of a platform that takes plans calls this (plan_loop.c), with a sink of its own */
#include "omcid.h"
#include "omcid_place.h"
#include "plan_feed.h"

#ifndef PLAN_SETTLE_MS
#define PLAN_SETTLE_MS 100u                                     /* after the last change of the MIB */
#endif
#define PLAN_LATEST_MS 1000u                                    /* after the first one, however busy the OLT is */

u64 plan_feed(struct omci_ctx *ctx, u64 now_ms, plan_sink take)
{
	static struct plan_room room;
	static u32 gen, seq, placed;
	static u64 first, last;
	static bool any, moved;
	const struct omcid_pl_map *m = omcid_place_map();
	const bool ran = m->compiled && (!any || placed != m->compiled_ms);
	if (!any || gen != ctx->mib->gen || seq != ctx->mib->seq) {
		if (!moved)
			first = now_ms;
		moved = true;
		last = now_ms;
	}
	any = true;
	gen = ctx->mib->gen;
	seq = ctx->mib->seq;
	placed = m->compiled_ms;
	if (!ran && !moved)
		return 0;
	if (!ran && now_ms - last < PLAN_SETTLE_MS && now_ms - first < PLAN_LATEST_MS)
		return MIN(last + PLAN_SETTLE_MS, first + PLAN_LATEST_MS);
	moved = false;
	plan_build(&room, ctx, ctx->mib);
	take(ctx, &room, ran, now_ms);
	return 0;
}
