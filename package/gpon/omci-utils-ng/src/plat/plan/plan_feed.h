/* SPDX-License-Identifier: GPL-2.0-only */
/* plan_feed.h — the way of a plan from the MIB to the platform: when one is made (plan_feed.c), what is known of the hardware (plan_hand.c),
 * and the loop's one call for both (plan_loop.c).
 * omcid itself calls three of them: plan_loop, plan_joins and plan_service. A platform that omcid drives entity by entity instead (plat/falcon) is
 * linked without this directory's files and defines the three: there is no plan, so there is nothing to do and nothing to say */
#ifndef PLAT_PLAN_FEED_H
#define PLAT_PLAN_FEED_H

#include "plat_plan.h"

/* what takes a plan that was made. placed: the placement of the services has just run. *r may be changed */
typedef void (*plan_sink)(struct omci_ctx *ctx, struct plan_room *r, bool placed, u64 now_ms);
/* at the end of every pass of the loop, behind omcid_svc_tick. -> when to call again at the latest, 0 = nothing is due */
u64 plan_feed(struct omci_ctx *ctx, u64 now_ms, plan_sink take);

/* the plan to the platform, unless it says what the last one said and all of that is known. true: what became of an object changed.
 * One that was cut (PLAT_UNSAID_ROOM) is not handed over: the last whole one stays in force, and plan_cut says so until a plan fits again */
bool plan_hand(struct plat *p, const struct plat_plan *now, bool placed, u64 now_ms);
bool plan_cut(void);
/* the last plan once more, when something of it is not known. *due: when that is, 0 = not at all */
bool plan_hand_again(struct plat *p, u64 now_ms, u64 *due);
/* what the last hand-over said of an object of the plan; NULL: the plan has none with that key. One the platform did not answer for, or
 * not in one voice, reads PLAT_NOT_KNOWN */
const struct plat_outcome *plan_outcome(plat_key key);
/* the objects of the last plan that are not in force, i from 0; NULL behind the last */
const struct plat_outcome *plan_odd(u32 i);
/* a key the platform answered for and nobody had asked about, the last one of this run; false: there was none */
bool plan_stranger(plat_key *key);
/* the service of the bridge port ME 47 `me47`: 0 = nothing to say · 1 = delivered, but for some of its GEM ports · 2 = not delivered ·
 * -1 = no plan is handed over here. With 1 and 2: *code for a page, why for a reader */
int plan_service(u16 me47, const char **code, char *why, u32 cap);

/* what the platform answered when it was asked for the router's joins. With PLAT_CANNOT no channel can be watched, and plan_service says so of
 * every service that is TV */
void plan_joins(int answer);

/* the loop's: the plan made when it is time, handed over, what became of it logged and shown. -> as plan_feed */
u64 plan_loop(struct omci_ctx *ctx, u64 now_ms);

#endif
