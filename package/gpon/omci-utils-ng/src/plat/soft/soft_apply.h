/* SPDX-License-Identifier: GPL-2.0-only */
/* soft_apply.h — plat_plan_apply for a chip that is only memory: what it has is a plan of its own, and soft.c forwards by that. It can be told
 * to behave badly, object by object: how omcid takes that is tested with it */
#ifndef PLAT_SOFT_APPLY_H
#define PLAT_SOFT_APPLY_H

#include "../plan/plat_plan.h"

enum soft_bad {
	SOFT_REFUSE,            /* PLAT_REFUSED, PLAT_CANNOT */
	SOFT_FULL,              /* PLAT_REFUSED, PLAT_FULL */
	SOFT_FAIL,              /* PLAT_NOT_KNOWN */
	SOFT_SILENT,            /* done, and no outcome */
	SOFT_TWICE,             /* done, and two outcomes that differ */
	SOFT_PAUSE,             /* done; it paused */
	SOFT_BAD_N
};
struct soft_hw {
	struct plan_room room;                                  /* what the chip has */
	const struct plat_plan *now;                            /* while a call runs: what it is to have */
	u32 kept, set, gone;                                    /* the last call: objects not touched, written, taken away */
	u32 wrong;                                              /* how often `was` named something the chip does not have so */
	struct { plat_key key; enum soft_bad what; u32 times; } bad[8]; u32 nbad;    /* key PLAT_NO_KEY: the whole call fails */
};
/* the next `times` calls behave so for that object. false: no room for more */
bool soft_bad(struct soft_hw *h, plat_key key, enum soft_bad what, u32 times);
int  soft_apply(struct soft_hw *h, const struct plat_plan *now, const struct plat_plan *was, const plat_key *unsure, u32 nunsure,
		struct plat_outcome *o, u32 *n);

#endif
