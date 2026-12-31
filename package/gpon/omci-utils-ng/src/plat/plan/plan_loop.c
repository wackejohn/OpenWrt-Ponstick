/* SPDX-License-Identifier: GPL-2.0-only */
/* plan_loop.c — omcid's loop on a platform that takes the finished plan: one call at the end of every pass */
#include "omcid.h"
#include "omcid_svc.h"
#include "omcid_tv.h"
#include "plan_feed.h"
#include "slog/slog.h"
#include <syslog.h>

static void told(void)
{
	static bool strange, cut;
	const struct plat_outcome *o;
	char t[PLAN_KEY_TEXT];
	plat_key k;
	for (u32 i = 0; (o = plan_odd(i)) != NULL; i++)
		slog(LOG_WARNING, "[omcid] the chip %s %s%s%s", o->state != PLAT_REFUSED ? "failed at" : o->why == PLAT_FULL ? "has no room for" : "cannot do",
		     plan_key_text(o->key, t), o->text[0] ? ": " : "", o->text);
	if (plan_cut() != cut) {
		cut = !cut;
		slog(cut ? LOG_WARNING : LOG_NOTICE, cut ? "[omcid] this line is larger than a plan can be (PLAN_ in plat/plan/plat_plan.h): what is in force stays as it is" :
		     "[omcid] the line fits into a plan again");
	}
	if (!strange && plan_stranger(&k)) {
		strange = true;
		slog(LOG_WARNING, "[omcid] the platform answered for %s, which is no part of what it was asked", plan_key_text(k, t));
	}
	omcid_svc_doc_again();
	omcid_tv_doc_again();
}

static void take(struct omci_ctx *ctx, struct plan_room *r, bool placed, u64 now_ms)
{
	if (plan_hand(ctx->plat, &r->p, placed, now_ms))
		told();
}

u64 plan_loop(struct omci_ctx *ctx, u64 now_ms)
{
	u64 due = plan_feed(ctx, now_ms, take), again;
	if (plan_hand_again(ctx->plat, now_ms, &again))
		told();
	return due && again ? MIN(due, again) : due ? due : again;
}
