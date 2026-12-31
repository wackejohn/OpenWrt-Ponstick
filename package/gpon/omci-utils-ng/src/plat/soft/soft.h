/* SPDX-License-Identifier: GPL-2.0-only */
/* soft.h — a forwarder over the plan: one frame in, the frames that come out. The stages of plat/plan/plat_plan.h in C, on real
 * Ethernet frames; the example for a platform, and what a platform's own forwarding is compared with. PURE; knows no OMCI */
#ifndef PLAT_SOFT_H
#define PLAT_SOFT_H

#include "../plan/plat_plan.h"

#define SOFT_MACS 1024u
#define SOFT_GROUPS 64u
#define SOFT_FRAME 2048u
struct soft {
	const struct plat_plan *p;
	u32 now_s;                                              /* the caller's clock */
	bool take_joins;                                        /* the core has asked for them */
	u8 own_mac[6], own_ip4[4], own_ip6[16];                 /* the module's own address; 0: none */
	struct soft_mac { u8 mac[6]; u16 table; plat_key bridge, port; u32 seen_s; } mac[SOFT_MACS]; u32 nmac;
	u8 group[SOFT_GROUPS][6]; u32 ngroup;                   /* the watched groups, as the MAC addresses their frames have */
};
struct soft_out {
	plat_key to;                                            /* an end, or a GEM port */
	bool cpu;                                               /* taken to the CPU: a join; `to`: where it came from */
	u8 prio;                                                /* upstream: what chose the GEM port */
	plat_key queue;
	const u8 *eth; u32 len;
};
typedef void (*soft_fn)(void *user, const struct soft_out *o);

/* a frame that enters at an end (towards the OLT), or of the GEM port `id` (from it): every frame that comes out -> out(). The number;
 * 0: it ends in here. -1: no such end. join: the core sends on a join it was given */
int soft_up(struct soft *s, plat_key end, bool join, const u8 *eth, u32 len, soft_fn out, void *user);
int soft_down(struct soft *s, u16 id, bool join, const u8 *eth, u32 len, soft_fn out, void *user);
/* the same by the flows of its direction (../plan/plat_flow.h); -2: the flow that fits is one that did not fold */
struct flow_room;
int soft_flow(struct soft *s, const struct flow_room *r, plat_key in, bool join, const u8 *eth, u32 len, soft_fn out, void *user);
/* a join of the router's as omcid is to see it (struct plat_frame): behind the rules it will go on by. out: room for SOFT_FRAME bytes. -> its
 * length, 0: they end it */
u32 soft_join(struct soft *s, plat_key end, const u8 *eth, u32 len, u8 *out, u8 *tags);
/* what came out as one line of text: "out router|self|management QUEUE HEX", "out gem GEMPORT PRIO QUEUE HEX", "cpu HEX" */
u32 soft_text(const struct plat_plan *p, const struct soft_out *o, char *buf, u32 cap);
/* Limits, queues and early drop are named in what comes out (the queue), not simulated */

#endif
