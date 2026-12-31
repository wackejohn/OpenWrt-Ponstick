/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_UNTAG_H
#define OMCID_UNTAG_H
#include "base/base.h"

struct omci_ctx;

#define OMCID_UT_CHECK_MS   180000u     /* the check's window after it is armed */

enum { OMCID_UT_K_NONE, OMCID_UT_K_REQUEST, OMCID_UT_K_ANSWER };
enum { OMCID_UT_P_NONE, OMCID_UT_P_DHCP, OMCID_UT_P_PPPOE };
/* one taken frame, classified */
struct omcid_ut_frame {
	bool up;                 /* entering from the router's port */
	s32  vid;                /* its outer tag's VID; -1 untagged */
	u8   kind, proto, msg;   /* msg: the DHCP message type / the PPPoE discovery code */
	u8   src[6], dst[6];
	u8   client[6];          /* DHCP: the client hardware address (an OFFER may be broadcast); PPPoE: = dst / src */
};
struct plat_frame;
/* 0 = a request or an answer (*f), < 0 = neither (a frame taken for another reason, one cut short, another DHCP / PPPoE message) */
int omcid_ut_parse(const struct plat_frame *in, struct omcid_ut_frame *f);
void omcid_ut_observe(const struct omcid_ut_frame *f, u32 now_ms);

/* arm the check (omcid_svc.c: the start, a re-registration, a router-side setting changed) */
void omcid_ut_check_arm(u32 now_ms);
/* every main-loop pass (omcid_svc_tick): the timers; the platform told to copy the frames or to stop, as the watch needs it.
 * Bit 1 = the published state changed (write the document) */
u32  omcid_ut_tick(struct omci_ctx *ctx, u32 now_ms);
/* are the frames copied, as omcid_ut_tick last left it */
bool omcid_ut_exc_on(void);
/* forget everything (the start, a MIB rebuilt keeps the check) */
void omcid_ut_reset(void);
/* the daemon's exit: no more copies. 0 = done or nothing to do */
int  omcid_ut_stop(struct omci_ctx *ctx);

/* UNAVAILABLE: the observer's precondition does not hold (above) — nothing was watched */
enum { OMCID_UT_C_OFF, OMCID_UT_C_WATCHING, OMCID_UT_C_ANSWERED, OMCID_UT_C_UNANSWERED, OMCID_UT_C_NO_REQUEST,
       OMCID_UT_C_UNAVAILABLE };
/* the reason code of a check that could not watch (published as `reason`; none = null) */
enum { OMCID_UT_REASON_NONE, OMCID_UT_REASON_OBSERVER };
struct omcid_ut_state {
	u8   check;                          /* OMCID_UT_C_* */
	u8   check_reason;                   /* OMCID_UT_REASON_*: the check could not watch */
	u8   check_proto;
	s32  check_vid;                      /* the VLAN the last answer came on (-1 untagged, -2 none) */
	u32  check_requests, check_answers;
	u32  check_since_ms;
};
const struct omcid_ut_state *omcid_ut_state(void);

#endif
