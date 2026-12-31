/* SPDX-License-Identifier: GPL-2.0-only */
/* plat_plan.h — THE PLAN: everything the module's forwarding does for a line, as finished data. A platform makes its hardware equal
 * to it and needs to know nothing of OMCI. Nothing in here names a chip, a table or an index of one.
 *
 * ================================ THE STAGES. This text is the rule; plat/soft/soft.c is the same text in C ================================
 *
 * Every stage reads the frame as the stage before it left it, tags and Ethertype anew. Only what ONE rule copies, it copies from the
 * frame as it came to that set of rules.
 *
 * WORDS
 *   end      where frames enter and leave on the inside: the router's port; ports of the module itself (what Linux sends from one begins
 *            at stage 1 like any other frame; there may be several, or none); and exactly one MANAGEMENT end, always there, on no bridge
 *            and in no operator VLAN: the module's own pages do not depend on what the OLT does.
 *   service  one port towards the OLT: a set of GEM ports on one bridge.
 *   tag      4 bytes at the place of the Ethertype whose TPID is 0x8100, 0x88a8 or a TPID some rule of the plan names. The outer tag
 *            is the first. An untagged frame has none. A frame with a tag of VLAN 0 is TAGGED: the two are never the same thing.
 *            Rules and filters see the two outer tags. What follows is payload and stays where it is: with three tags and more the
 *            Ethertype is the field behind the second tag, which is the third one's TPID.
 */
/* RULES (struct plat_vset) — the first rule that fits decides, the rest are not looked at. A rule fits when the frame has exactly the
 *   rule's number of tags (three and more count as two), each tag is as `is` says, and the Ethertype is listed (or none is). `drop`:
 *   the frame ends here. Else `pop` outer tags are taken off and `push` put on, put[0] outermost. A put copies only from a tag the
 *   rule matched: from the OUTER in a rule for one or two tags, from the INNER in a rule for two; a rule for untagged frames has
 *   nothing to copy but the priority of the frame's DSCP. No rule fits: the frame goes on unchanged. The key PLAT_NO_KEY in the
 *   place of a set: unchanged as well.
 *
 * FROM AN END TOWARDS THE OLT
 *   0  Local traffic, on the router's port alone: a frame to the module's own MAC address, and the address resolution (ARP, neighbour
 *      discovery) for the module's own address, go to the management end, once, and not on. Every other frame is untouched by this
 *      stage, one to the router's own address included. It holds under every plan, an empty one too.
 *   1  Joins: where the core has asked for them, an IGMP or MLD frame goes to the CPU instead of on. What the core sends on for it
 *      goes on here, by the rules `vup_join` in place of `vup`, where the end has them. (From the OLT likewise, before stage 2.)
 *   2  Rules: the end's `vup`.
 *   3  Filter: the end's `fup`. An end without a bridge: the frame ends here.
 *   4  Bridge: the source address is learned (below). A frame to a learned address goes to the port it was learned on and to no
 *      other; if that is the port it came from, it ends. A frame to the broadcast address, a multicast one, or an address not
 *      learned goes to EVERY other port of the bridge, ends and services, one copy each; an address not learned only where the
 *      bridge has `flood_unknown`.
 *      To another end: on with stage 5 of the other direction. No GEM port is in it: stage 6 is `vdown` there, never `vdown_tv`, and
 *      the platform's plain queue.
 *   5  Leaving through the service: its filter `fup`, then LEAVING (below).
 *   6  Priority 0 to 7: the outer tag's (VLAN 0 too). Untagged: with `by_dscp` that of an IPv4 or IPv6 frame's DSCP in `dscp_prio`,
 *      every other untagged frame `untagged_prio`. gem_up[priority] is the GEM port; PLAT_NO_KEY: the frame ends here.
 *   7  Rules: the GEM port's `vup`. Then the GEM port's upstream limit, then its queue `queue_up`.
 */
/* FROM THE OLT
 *   1  A frame of a GEM port the plan does not have, or has without `down`, ends. The GEM port's downstream limit.
 *   2  Rules: the GEM port's `vdown`.
 *   3  Once for EACH service that lists the GEM port in `gem_down`: the service's filter `fdown`. (Two services of one
 *      bridge that list the same GEM port are two ways into it: what passes both comes out twice.)
 *   4  Bridge: as above, but never to another service: what comes from the OLT does not go back to it. From a `multicast` GEM port
 *      no source address is learned, and a frame to a multicast address goes only to the ends that watch its group
 *      (plat_group_set; without one it ends). The broadcast address is not a multicast one.
 *   5  Leaving through the end: its filter `fdown`, then LEAVING.
 *   6  Rules: the end's `vdown`; for a frame of a `multicast` GEM port `vdown_tv` instead, where the end has one. Then the queue the
 *      GEM port names in `queue_down`.
 */
/* FILTER (struct plat_filter) — untagged frames pass when `untagged`. Tagged ones by `tagged`: all, none, those the list has, those it
 *   has not. The list has a frame when (its outer tag's TCI & mask) equals (an entry & mask).
 *
 * LEAVING — what may leave the bridge through a port. A frame of a protocol in `drop` ends. Then `mac`, apart for destinations and for
 *   sources: an entry that says drop ends a frame with its address; where entries say pass, only frames with one of their addresses go on.
 *
 * LEARNING — an address is learned on the port a frame came in through, where that port has `learn`, for the bridge and the frame's
 *   outer VLAN. Every VLAN in the bridge's `own` list has a table of its own; all others, and untagged frames, share one. (Two services
 *   behind one gateway address: with one table for both, the frames of one would go to the port of the other and end at its filter.)
 *   A platform that gives EVERY VLAN a table of its own may do so where the bridge has `flood_unknown`: an address it does not find
 *   goes to all, as if it had not been learned. Learned on another port: it moves. A port that has learned `mac_limit` addresses (0: as
 *   many as fit) learns no more: at the limit a frame with a new address ends, with a full table and no limit it goes on. Forgotten after
 *   `aging_s` without a frame, and at once when the bridge goes, or the port goes or leaves for another bridge.
 *
 * QUEUES — of one T-CONT, or of the router's port: the lowest `prio` first; queues of one priority by `weight`.
 */
#ifndef PLAT_PLAN_H
#define PLAT_PLAN_H

#include "base/base.h"
#include "../../src/omcid/omcid_plat.h"   /* enum plat_pon: the rest of what a platform is */

#define PLAT_PLAN_VERSION 1u

/* A key names a thing: its kind, the ME it comes from, and a number that is new for every new thing. A thing that stays keeps its key
 * from plan to plan; a key never comes back for another one (another GEM port id in the same ME: another key; a MIB reset: all new). The
 * kind is part of the number: no two things of a plan have the same key, of whatever kinds they are.
 * To a platform it is only a number. */
typedef u64 plat_key;
#define PLAT_NO_KEY 0u
enum plat_kind { PLAT_K_ROUTER = 1, PLAT_K_SELF, PLAT_K_MANAGEMENT, PLAT_K_BRIDGE, PLAT_K_SERVICE, PLAT_K_GEM, PLAT_K_TCONT, PLAT_K_QUEUE, PLAT_K_VUP,
		 PLAT_K_VDOWN, PLAT_K_N };
#define PLAT_KEY(kind, num, cls, inst) ((u64)(kind) << 56 | (u64)((num) & 0xffffffu) << 32 | (u32)(cls) << 16 | (u32)(inst))
static inline u32 plat_key_kind(plat_key k) { return (u32)(k >> 56); }

#define PLAT_ANY  0xffffu                                       /* vid, tpid: any */
#define PLAT_ANY8 0xffu                                         /* pcp, de: any */
struct plat_tag_is { u16 vid, tpid; u8 pcp, de; };
enum plat_from { PLAT_FROM_VALUE, PLAT_FROM_OUTER, PLAT_FROM_INNER, PLAT_FROM_DSCP };   /* DSCP: the priority only, by the set's `dscp_prio` */
struct plat_tag_put {
	u8 vid_from, tpid_from, pcp_from, de_from;              /* enum plat_from */
	u16 vid, tpid; u8 pcp, de;                              /* PLAT_FROM_VALUE's */
};
struct plat_vrule {
	u32 tags;                                               /* 0, 1, 2 */
	struct plat_tag_is is[2];                               /* [0] the outer; as many as `tags` */
	u32 neth; u16 eth[2];                                   /* 0: any Ethertype */
	bool drop;
	u8 pop; u32 push;                                       /* pop <= tags */
	struct plat_tag_put put[2];                             /* [0] the outer */
};
struct plat_vset {
	plat_key key;
	u32 n; const struct plat_vrule *r;
	u8 dscp_prio[64];                                       /* for PLAT_FROM_DSCP; a frame that is not IP: 0 */
};

enum plat_tagged { PLAT_TAGGED_ALL, PLAT_TAGGED_NONE, PLAT_TAGGED_LISTED, PLAT_TAGGED_UNLISTED };
struct plat_filter { bool untagged; u8 tagged; u16 mask; u32 n; u16 tci[13]; };   /* tci: priority 0xe000, VLAN 0x0fff */

struct plat_mac { u8 addr[6]; bool source, drop; };
/* protocols, by what a frame is: destination and Ethertype behind the tags (G.988 9.3.9) */
enum { PLAT_P_IP4_MC = 1u << 0, PLAT_P_IP6_MC = 1u << 1, PLAT_P_IP4_BC = 1u << 2, PLAT_P_RARP = 1u << 3, PLAT_P_IPX = 1u << 4, PLAT_P_NETBEUI = 1u << 5,
       PLAT_P_APPLETALK = 1u << 6, PLAT_P_BRIDGE_MGMT = 1u << 7, PLAT_P_ARP = 1u << 8, PLAT_P_PPPOE_BC = 1u << 9 };

struct plat_limit { u32 rate, peak, burst, peak_burst; };       /* bytes per second, bytes; peak 0: no limit */

struct plat_tcont { plat_key key; u16 alloc_id; bool weighted; };
/* early drop: none below `from` bytes, all from `all` on, between them a chance rising to `chance` / 4096. A wish: a platform says what
 * it made of it */
struct plat_shed { u32 from, all; u16 chance; };
/* the size an OLT reads of a queue is the platform's: its highest threshold as the hardware counts it (Falcon: in blocks of 48 bytes) */
struct plat_queue {
	plat_key key, tcont;                                    /* tcont PLAT_NO_KEY: a queue towards the router */
	u16 prio; u8 weight;
	struct plat_shed green, yellow;                         /* by drop precedence */
	u8 average;                                             /* the filling is averaged over 2^average looks */
};

struct plat_gem {
	plat_key key; u16 id;
	bool up, down, multicast;
	plat_key vup, vdown;                                    /* rules of this GEM port alone */
	plat_key queue_up, queue_down;                          /* PLAT_NO_KEY: the platform's plain one */
	struct plat_limit lup, ldown;
	u8 key_ring;                                            /* which keys encrypt it; 0: none told. GPON's encryption is PLOAM's, not the plan's */
};

struct plat_bridge {
	plat_key key;
	bool flood_unknown;
	u32 aging_s;
	u32 nown; const u16 *own;                               /* the VLANs with an address table of their own */
};
struct plat_service {
	plat_key key, bridge;
	struct plat_filter fup, fdown;
	u16 drop; u32 nmac; const struct plat_mac *mac;         /* LEAVING */
	bool learn; u16 mac_limit;
	plat_key gem_up[8];
	u8 untagged_prio; bool by_dscp; u8 dscp_prio[64];
	u32 ngem_down; const plat_key *gem_down;
};
struct plat_end {
	plat_key key, bridge;                                   /* the key's kind: PLAT_K_ROUTER, _SELF or _MANAGEMENT */
	plat_key vup, vdown, vup_join, vdown_tv;                /* the last two: PLAT_NO_KEY, or not in force: the plain ones */
	struct plat_filter fup, fdown;
	u16 drop; u32 nmac; const struct plat_mac *mac;         /* LEAVING */
	bool learn; u16 mac_limit;
};

/* what the line has and this plan does not say. Never silent: a platform and a page show it */
enum { PLAT_UNSAID_ROOM = 1u << 0,                              /* a list was full: such a plan is no plan, and no platform sees it */
       PLAT_UNSAID_VLAN = 1u << 1,                              /* a VLAN operation, or a rule no struct plat_vrule can say */
       PLAT_UNSAID_MAC  = 1u << 2,                              /* MAC address filters */
       PLAT_UNSAID_TV   = 1u << 3 };                            /* the TV's tags */
struct plat_plan {
	u32 number;                                             /* counts the plans of one run */
	u32 unsaid;                                             /* PLAT_UNSAID_* */
	u8 pon; u16 gem_payload_max;                            /* 0: not told */
	u32 nend, nbridge, nsvc, ngem, ntcont, nqueue, nvset;
	const struct plat_end *end; const struct plat_bridge *bridge; const struct plat_service *svc; const struct plat_gem *gem;
	const struct plat_tcont *tcont; const struct plat_queue *queue; const struct plat_vset *vset;
};

/* ================================ THE HAND-OVER ================================
 *
 * omcid hands over the whole plan whenever it changed. A line that is too large for one (PLAN_, below) is not cut to size: what is in force
 * stays, and omcid says so. It keeps two things apart: the plan it wants (`now`), and what it KNOWS the
 * hardware to have. The second is made of the outcomes alone, never of the plans that were sent. */
/* what became of one object, by its key: as the hardware is at the return, against `now`
 *   PLAT_IN_FORCE   the hardware is as `now` says: it has the object as written, or nothing of it is left where `now` has it no more. `why` is
 *                   PLAT_OK. An empty `text`: exactly as written; else the text is what differs
 *   PLAT_REFUSED    the hardware has nothing of it, of an earlier form of it neither. `why`: PLAT_CANNOT or PLAT_FULL. Only for an object of
 *                   `now`: a key `now` has not cannot be refused, and is read as PLAT_NOT_KNOWN
 *   PLAT_NOT_KNOWN  something failed on the way: all of it may be there, a part, or its earlier form. `why`: PLAT_FAILED
 * `paused` is apart from all of that: its frames stopped for a moment, whether it changed or not, and an object in force exactly as written
 * may have paused too. With PLAT_NOT_KNOWN: at least once, as far as the platform saw. omcid keeps it with the outcome (who holds flows
 * learned before the pause has to look at them again). */
enum plat_state { PLAT_IN_FORCE, PLAT_REFUSED, PLAT_NOT_KNOWN };
struct plat_outcome { plat_key key; u8 state; s8 why; bool paused; char text[64]; };

/* Make the hardware equal to `now`.
 *   was      what is known to be in force: a plan that holds these objects alone, each as it is in force. An object that is equal in
 *            both, and refers to none that changed (rules, queue, T-CONT, GEM port, bridge), is not touched. One that `was` has and `now`
 *            has not goes. NULL: nothing is known at all, as at the start; whatever the hardware forwards is cleared first
 *   unsure   the keys of which something may be there: read back or cleared, never taken for unchanged. Some are in `now`, some in neither
 *   o, *n    room for that many outcomes -> how many were written: exactly ONE for each distinct key in `now`, `was` and `unsure` together.
 *            A key in several of them gets one. One left out, or there twice with different answers, is PLAT_NOT_KNOWN: a platform that
 *            forgets an object is asked again, not believed. A key nobody asked about is ignored, and logged once
 * New things are made before old ones go, where the room allows it. An object that refers to a refused one is the platform's to judge: a
 * service lives without one of its GEM ports, an end without its rules for joins and for TV (`vup_join`, `vdown_tv`: a chip that cannot do
 * TV carries the internet all the same); a GEM port does not forward without its rules.
 * Everything passed belongs to omcid and holds until the return: what a platform keeps, it copies. It returns within a second.
 * 0: the outcomes say what is in force · PLAT_CANNOT: this platform forwards nothing yet, as if it had refused every object (PLAT_CANNOT) · any
 * other value (for the log): *n and the outcomes are not read, and nothing is known of any object from here on.
 * What was refused is asked for again with every later plan; what is not known at the next one, and once more after ten seconds */
struct plat;
int plat_plan_apply(struct plat *p, const struct plat_plan *now, const struct plat_plan *was, const plat_key *unsure, u32 nunsure,
		    struct plat_outcome *o, u32 *n);

/* The whole of that for a platform that sets its hardware up object by object: it writes the functions below, and its plat_plan_apply is
 *     return plan_walk(&my_ops, p, now, was, unsure, nunsure, o, n);
 * plan_walk finds out what is new, what changed and what has to go, calls for each object by itself, in an order in which what an object
 * refers to is there before it, and writes the outcomes. An object without what it needs is not asked for; one that can do without is, and its
 * outcome names what is missing: look every key up, one that is not in your table is as PLAT_NO_KEY. New objects come before the old ones
 * go; one that found no room (PLAT_FULL) is tried once more behind them.
 * The answers: 0 · PLAT_CANNOT, PLAT_FULL: nothing of the object is there now · any other: it failed, and nobody knows what is there. A function
 * may write x->text and x->paused, nothing else of *x. `obj` is what the key's kind says: PLAT_K_GEM a struct plat_gem, _VUP and _VDOWN a
 * struct plat_vset, the three ends a struct plat_end ... */
struct plan_ops {
	int (*clear)(void *hw);                                 /* everything the hardware forwards goes: nobody knows what it has */
	int (*add)(void *hw, plat_key key, const void *obj, struct plat_outcome *x);
	/* it is there as `was`. When the two say the same, something it refers to changed: a chip that keeps nothing of that with the object
	 * answers 0. NULL in the place of the function: the object is taken away and added anew */
	int (*change)(void *hw, plat_key key, const void *obj, const void *was, struct plat_outcome *x);
	int (*remove)(void *hw, plat_key key, const void *was); /* was NULL: a part of it may be there, or nothing */
};
int plan_walk(const struct plan_ops *op, void *hw, const struct plat_plan *now, const struct plat_plan *was, const plat_key *unsure, u32 nunsure,
	      struct plat_outcome *o, u32 *n);

/* the multicast groups the router's port watches: they come and go with the joins, without a new plan. exclude: every source but these.
 * A group set again is changed. 0 = done; else the group's channel does not reach the router */
struct plat_group { u16 vid; bool v6, exclude; u8 addr[16]; u32 nsrc; const u8 (*src)[16]; };     /* vid 0: untagged; v4: the first 4 bytes */
int plat_group_set(struct plat *p, const struct plat_group *g);
int plat_group_del(struct plat *p, const struct plat_group *g);         /* its sources say nothing */

/* the room a plan is made in, by the builder and by the reader. A list that is full sets PLAT_UNSAID_ROOM */
#define PLAN_ENDS 8u
#define PLAN_BRIDGES 16u
#define PLAN_SVCS 64u
#define PLAN_GEMS 128u
#define PLAN_TCONTS 64u
#define PLAN_QUEUES 256u
#define PLAN_VSETS 64u
#define PLAN_RULES 2048u
#define PLAN_KEYS 512u
#define PLAN_VIDS 256u
#define PLAN_MACS 512u
struct plan_room {
	struct plat_plan p;
	struct plat_end end[PLAN_ENDS];
	struct plat_bridge bridge[PLAN_BRIDGES];
	struct plat_service svc[PLAN_SVCS];
	struct plat_gem gem[PLAN_GEMS];
	struct plat_tcont tcont[PLAN_TCONTS];
	struct plat_queue queue[PLAN_QUEUES];
	struct plat_vset vset[PLAN_VSETS];
	struct plat_vrule rule[PLAN_RULES]; u32 nrule;
	plat_key gkey[PLAN_KEYS]; u32 ngkey;
	u16 vid[PLAN_VIDS]; u32 nvid;
	struct plat_mac mac[PLAN_MACS]; u32 nmac;
};
void plan_room_start(struct plan_room *r);                      /* empty, its lists tied to the plan */
/* the next free entry of a list of `cap`, zeroed; NULL and PLAT_UNSAID_ROOM when it is full */
void *plan_take(struct plan_room *r, void *list, u32 *n, u32 cap, u32 size);

/* for the hand-over and for a platform that keeps the plan: every object, i from 0, with its key (NULL behind the last) · the one with a key
 * (NULL: none) · do two objects of one key say the same · do two plans, their numbers apart · a plan of one's own (false: no room, and *to is
 * empty; a plan that was built or read in a room fits into every other) · without one object */
#define PLAN_OBJECTS (PLAN_ENDS + PLAN_BRIDGES + PLAN_SVCS + PLAN_GEMS + PLAN_TCONTS + PLAN_QUEUES + PLAN_VSETS)
const void *plan_object(const struct plat_plan *p, u32 i, plat_key *key);
const void *plan_find(const struct plat_plan *p, plat_key key);
bool plan_same(plat_key key, const void *a, const void *b);
bool plan_equal(const struct plat_plan *a, const struct plat_plan *b);
bool plan_copy(struct plan_room *to, const struct plat_plan *from);
void plan_drop(struct plan_room *r, plat_key key);
/* a key as text, "gem/268/0x0105#7" ("null": none), and back */
#define PLAN_KEY_TEXT 40u
char *plan_key_text(plat_key k, char out[PLAN_KEY_TEXT]);
bool plan_key_read(const char *t, plat_key *k);

/* the plan as one line of JSON, and back. Keys are texts ("gem/268/0x0105#7") */
int plan_write(const struct plat_plan *p, char *buf, u32 cap);  /* its length, -1: it did not fit */
int plan_read(struct plan_room *r, const char *text, u32 len);  /* 0, -1: not a plan of this version (*r is not to be used) */

/* the builder: the MIB with the overlay in force -> the plan. Asks the chip nothing */
struct omci_ctx;
struct mib;
void plan_build(struct plan_room *r, struct omci_ctx *ctx, struct mib *mib);

#endif
