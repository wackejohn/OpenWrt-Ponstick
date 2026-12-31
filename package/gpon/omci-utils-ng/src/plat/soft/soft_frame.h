/* SPDX-License-Identifier: GPL-2.0-only */
/* soft_frame.h — what a frame is, for both forwarders: its tags, its Ethertype, its DSCP, whether it is a join or the module's own, and
 * whether it may leave through a port (LEAVING). And what a bridge has learned (LEARNING) */
#ifndef PLAT_SOFT_FRAME_H
#define PLAT_SOFT_FRAME_H

#include "soft.h"

struct frame { u8 b[SOFT_FRAME]; u32 len; };
bool frame_take(struct frame *f, const u8 *eth, u32 len);
bool frame_is_tag(const struct plat_plan *p, u32 tpid);
u32  frame_tags(const struct plat_plan *p, const struct frame *f);              /* 0, 1, 2 and more */
u16  frame_tci(const struct frame *f, u32 i);
bool frame_dscp(const struct plat_plan *p, const struct frame *f, u8 *dscp);    /* false: not an IP frame */
bool frame_is_join(const struct plat_plan *p, const struct frame *f);           /* IGMP; MLD: ICMPv6 130 to 132 or 143 behind hop-by-hop */
bool frame_is_local(const struct soft *s, const struct frame *f);               /* stage 0 */
bool frame_leaves(const struct plat_plan *p, u16 drop, const struct plat_mac *m, u32 n, const struct frame *f);

/* table: 0 the one that is shared, else the VLAN. mac_forget: at every frame, before the two others: what is too old goes, and what
 * was learned on a port that is on that bridge no more */
void mac_forget(struct soft *s);
struct soft_mac *mac_known(struct soft *s, plat_key bridge, u16 table, const u8 *mac);
/* false: the port is at its address limit and this one is new: the frame ends */
bool mac_learn(struct soft *s, plat_key bridge, u16 table, plat_key port, const u8 *mac);

#endif
