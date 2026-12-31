/* SPDX-License-Identifier: GPL-2.0-only */
/* plat_flow.h — THE FLOWS: the plan's stages folded into one step, for a chip that classifies a frame once. For each direction ONE
 * ordered list; the first flow that fits a frame decides, all others are not looked at. Made from a finished plan alone
 * (flows_fold); nothing is in them that the stages of plat_plan.h do not say, and plat/soft holds the two against each other.
 *
 * WHAT A FLOW IS
 *   in       where the frame comes in: an end (towards the OLT) or a GEM port (from it). `join`: a join the core sends on, where the end
 *            has rules of its own for them. Every other join of an end takes the end's plain flows.
 *   match    all of it on the frame AS IT CAME: how many tags (a set of 0, 1, 2 and "3 and more"), each of the two outer tags as in a
 *            rule of the plan, the Ethertype behind them, and, where a priority hangs on it, a set of DSCPs, which only an IPv4 or
 *            IPv6 frame has. The destination address is in no match: no stage but LEAVING and the address table asks for it.
 *   outputs  none: the frame ends. Else to EACH output a copy, with that output's own edit: `pop` tags off, `push` on, put[0] outermost.
 *            What put copies, it copies from the frame as it came. Then the GEM port's or the end's queue.
 *   ORDER    as listed. The flows of one `in` stand together; between two different ones the order means nothing. A frame that no
 *            flow fits ends, so a list does not close with a flow that drops.
 *
 * WHAT STAYS IN THE PLAN and is not repeated here: the GEM ports with their limits, T-CONTs, queues, a port's `mac_limit`, a bridge's
 *   `aging_s`; stage 0 (the module's own address) and the taking of joins, which come before any flow.
 *
 * ADDRESSES. The match does not know what was learned; the outputs do. An output is taken when the frame is for the broadcast or a
 *   multicast address; for another address, when the address was learned on the output's `port`, or not at all and the bridge has
 *   `flood_unknown`. It is looked for in the table (`bridge`, `table`): table 0 is the bridge's shared one, else a VLAN's own.
 *   `learn`  what the frame's source address teaches: that it is behind these ports, in these tables.
 *   `needs_table`: the flow cannot be right without looking: two outputs of one bridge, or a bridge that does not flood. In every
 *   other flow a platform may leave the table out and send to the outputs: that differs from the stages only for an address that was
 *   learned elsewhere, and there the stages lose the frame or keep it on its own side.
 *   A frame without an output teaches nothing. (In the stages it does: an address the OLT sends on a VLAN nobody takes can move in
 *   the shared table and cost another VLAN its frames. The flows leave that out.)
 *
 * WHAT DOES NOT FOLD, and is named, never left out in silence
 *   LEAVING  protocols and MAC addresses that may not leave through a port: they would multiply every flow by addresses. An output
 *            whose port has such a rule says `leaving`; the platform asks the plan's port, for that output alone, after the flow.
 *   groups   `groups` on an output: from a multicast GEM port, a multicast frame is for the watched groups only (plat_group_set).
 *   unfolded a flow that says why instead of outputs: the frames that fit it have to go through the stages (or end, and the
 *            platform says so). PLAT_UF_THIRD: rules take tags off a frame with three and then ask for one a flow cannot match.
 *            PLAT_UF_MASK: a filter that compares part of a VLAN number, or a rule that asks for a tag's TPID as Ethertype.
 *   `cut`    a list was full: what is missing is every flow behind the last one. Such a list is not to be used.
 */
#ifndef PLAT_FLOW_H
#define PLAT_FLOW_H

#include "plat_plan.h"

struct plat_match {
	u8 tags;                                                /* bit n: a frame with n tags; bit 3: three and more */
	struct plat_tag_is is[2];                               /* asked only for tags every frame of `tags` has */
	u32 neth; u16 eth[2];
	u64 dscp;                                               /* bit n: DSCP n; 0: not asked */
};
struct plat_flow_put { struct plat_tag_put t; plat_key dscp; }; /* PLAT_FROM_DSCP: by the `dscp_prio` of this rule set of the plan */
struct plat_flow_at { plat_key port, bridge; u16 table; };
struct plat_flow_out {
	plat_key to;                                            /* a GEM port, an end */
	struct plat_flow_at at;                                 /* the port it leaves the bridge through: the service, the end */
	u8 pop; u32 push; struct plat_flow_put put[4];
	plat_key queue;
	bool leaving, groups;
};
enum { PLAT_UF_THIRD = 1, PLAT_UF_MASK };
struct plat_flow {
	plat_key in; bool join;
	struct plat_match m;
	u8 unfolded;                                            /* 0, or PLAT_UF_* */
	bool needs_table;
	u32 nlearn; const struct plat_flow_at *learn;           /* a port at its `mac_limit`: a new address's outputs in its bridge end */
	u32 nout; const struct plat_flow_out *out;
};

#define FLOWS_MAX 8192u
struct flow_room {
	bool cut;
	u32 n; struct plat_flow f[FLOWS_MAX];                   /* one direction */
	u32 nout; struct plat_flow_out out[2u * FLOWS_MAX];
	u32 nlearn; struct plat_flow_at learn[2u * FLOWS_MAX];
};
/* the flows of a direction, as the stages split them; then with every flow taken out that another one says as well */
void flows_fold(struct flow_room *r, const struct plat_plan *p, bool down);
void flows_merge(struct flow_room *r);

#endif
