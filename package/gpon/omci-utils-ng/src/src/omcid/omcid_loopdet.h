/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_LOOPDET_H
#define OMCID_LOOPDET_H
#include "omcid.h"
#include "base/base.h"

void omcid_loopdet_tick(struct omci_ctx *ctx, u64 now_ms);
u64  omcid_loopdet_next_deadline(void);   /* absolute ms of the next due timer, 0 = none */
int  omcid_loopdet_event(struct omci_ctx *ctx, u16 instance, u16 uni_me_id);

#endif
