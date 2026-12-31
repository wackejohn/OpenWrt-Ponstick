/* SPDX-License-Identifier: GPL-2.0-only */
/* plat_template.c — an empty platform: copy the directory, give it your chip's name, and fill it in (PORTING.md says in which order).
 *
 * Every function omcid asks for is here, in the order of the headers that explain them: src/omcid/omcid_plat.h, plat/plan/plat_plan.h. Each has
 * the least it can answer without a lie, mostly PLAT_CANNOT, and a line on what belongs in it. The stage of PORTING.md that needs it
 * is in brackets. omcid starts on it as it is.
 */
#include "omcid_plat.h"
#include "plan/plat_plan.h"
#include "str/str.h"
#include <string.h>

/* yours: the driver's descriptors, what the hardware has, whatever you need from call to call */
struct plat {
	int unused;
};
static struct plat g_plat;

/* THE NUMBERS OF YOUR CHIP [1]. They go into what the OLT is shown: fewer than the chip has is right, more is not */
static const struct plat_caps g_caps = {
	.pon = PLAT_PON_GPON,
	.bridges = 8, .bridge_ports = 64, .mappers = 32, .vlan_rules = 64,
	.tconts = 8, .queues_up = 8, .router_ports = 1, .queues_down = 8, .gem_ports = 64,
	.queue_bytes_up = 512u * 1024u, .queue_bytes_down = 256u * 1024u,
};

/* ---- before the chip is opened ---- */
/* [3] is there a setting outside omcid that keeps the line down? */
int plat_line_held(void) { return PLAT_CANNOT; }
/* [3] switch the chip's Dying Gasp on or off, where it has one */
void plat_last_gasp_set(bool announce) { (void)announce; }
/* [3] off for 200 ms and on again, if the line is on: the OLT sets the module up anew after a restart of omcid */
enum plat_cycle plat_line_cycle(void) { return PLAT_CYCLE_NO_CHIP; }

/* ---- the chip ---- */
/* [2] open the driver; PLAT_FAILED ends omcid. `ctx` is not yours */
int plat_open(struct plat **p, struct omci_ctx *ctx)
{
	(void)ctx;
	*p = &g_plat;
	return 0;
}
/* [2] close it. What the chip forwards goes on */
void plat_close(struct plat *p) { (void)p; }
const struct plat_caps *plat_caps(const struct plat *p) { (void)p; return &g_caps; }
/* [2] switch the driver's events and its OMCI channel on; [3] does the OLT's emergency stop hold? */
int plat_begin(struct plat *p, bool *stopped) { (void)p; *stopped = false; return 0; }
/* [3] wait for the transmitter, then switch the line on, if it is off */
int plat_start(struct plat *p, struct plat_started *s) { (void)p; memset(s, 0, sizeof *s); return 0; }

/* ---- the OMCI channel, and what happens by itself ---- */
/* [2] the descriptors to wait on, the one with the OMCI messages first; how many */
u32 plat_fds(const struct plat *p, int fds[PLAT_FDS_MAX]) { (void)p; (void)fds; return 0; }
/* [2] read the next event of `fd` without waiting: an OMCI message, [3] a sign-in, an alarm, a link, [6] a join. 1 = *e holds it */
int plat_event(struct plat *p, int fd, struct plat_event *e) { (void)p; (void)fd; e->ev = PLAT_EV_NONE; return 0; }
/* [later] what has to be done now and then, where the driver does not do it by itself */
u64 plat_tick(struct plat *p, u64 now_ms) { (void)p; (void)now_ms; return 0; }
/* [2] hand the message to the driver: 40 bytes of a plain one and its 4 of trailer, more of an extended one */
int plat_omci_send(struct plat *p, const u8 *msg, u32 len) { (void)p; (void)msg; (void)len; return PLAT_CANNOT; }
/* [6] have the chip bring joins (IGMP, MLD) to the CPU instead of forwarding them */
int plat_frame_want(struct plat *p, u32 kinds, bool on) { (void)p; (void)kinds; (void)on; return PLAT_CANNOT; }
/* [6] send the last one on to where it was going */
int plat_frame_pass(struct plat *p) { (void)p; return PLAT_CANNOT; }
/* only for a chip that collects the sections of a firmware image by itself: for every other this is the finished answer */
int  plat_sections_keep(struct plat *p, bool keep) { (void)p; (void)keep; return PLAT_CANNOT; }
long plat_sections_read(struct plat *p, u8 *window, u32 cap) { (void)p; (void)window; (void)cap; return PLAT_CANNOT; }
int  plat_sections_put(struct plat *p, const u8 *window, u32 len) { (void)p; (void)window; (void)len; return PLAT_CANNOT; }

/* ---- sign-in and identity ---- */
/* [3] hand the driver the serial number and the password the module signs in with; never log them */
int plat_id_set(struct plat *p, u32 which, const struct plat_id *id) { (void)p; (void)which; (void)id; return PLAT_CANNOT; }
/* [3] what the driver has */
int plat_id_get(struct plat *p, u32 which, struct plat_id *id) { (void)p; (void)which; memset(id, 0, sizeof *id); return PLAT_CANNOT; }
/* [later] the bytes the router reads over I2C, where the module's identity is kept there */
int plat_eeprom_get(struct plat *p, u32 page, u16 at, u8 *buf, u16 len)
{ (void)p; (void)page; (void)at; (void)buf; (void)len; return PLAT_CANNOT; }
/* [3] the line on or off, and which it is */
int plat_line_set(struct plat *p, bool on) { (void)p; (void)on; return PLAT_CANNOT; }
int plat_line_get(struct plat *p, bool *on) { (void)p; (void)on; return PLAT_CANNOT; }
/* [3] the state of the sign-in: 5 is O5 */
int plat_signin_get(struct plat *p, struct plat_signin *s) { (void)p; (void)s; return PLAT_CANNOT; }
/* [3] the ONU-ID and the response time, for the log */
int plat_ranging_get(struct plat *p, struct plat_ranging *r) { (void)p; (void)r; return PLAT_CANNOT; }

/* ---- the router's ports: as many as g_caps says (a stick has one), port 0 the first ---- */
int plat_port_of(const struct plat *p, u32 uni, u8 *port) { (void)p; *port = (u8)uni; return uni < g_caps.router_ports ? 0 : PLAT_CANNOT; }
int plat_port_present(struct plat *p, u32 uni) { (void)p; return uni < g_caps.router_ports; }
/* [4] what the OLT sets of the port; the port goes from the MIB: off, unless it leads to the module's own page */
int plat_port_set(struct plat *p, u32 uni, const struct plat_port *want) { (void)p; (void)uni; (void)want; return PLAT_CANNOT; }
int plat_port_drop(struct plat *p, u32 uni) { (void)p; (void)uni; return PLAT_CANNOT; }
/* [4] the port to the router, on: omcid ends, and the module's own page has to stay reachable */
int plat_host_port_on(struct plat *p) { (void)p; return PLAT_CANNOT; }
/* [4] the link on or off (the OLT locks the port), and whose frames pass while the link stays */
int plat_port_on(struct plat *p, u32 uni, bool on, struct plat_link *l) { (void)p; (void)uni; (void)on; (void)l; return PLAT_CANNOT; }
int plat_port_pass(struct plat *p, u32 uni, enum plat_pass what) { (void)p; (void)uni; (void)what; return PLAT_CANNOT; }
/* [4] is the link up? · [4] its kind: 47 is 10 / 100 / 1000BASE-T, 0 not known */
int plat_port_works(struct plat *p, u32 uni, bool *works) { (void)p; (void)uni; (void)works; return PLAT_CANNOT; }
int plat_port_type(struct plat *p, u32 uni, u8 *type) { (void)p; (void)uni; (void)type; return PLAT_CANNOT; }
/* nothing asks for 802.1X here: the finished answer for a chip without it */
int plat_port_auth_off(struct plat *p, u32 uni) { (void)p; (void)uni; return 0; }
/* the search for a loop behind the port: few OLTs ask for it */
int plat_loop_init(struct plat *p) { (void)p; return PLAT_CANNOT; }
int plat_loop_watch(struct plat *p, u32 uni, bool on, bool cut) { (void)p; (void)uni; (void)on; (void)cut; return PLAT_CANNOT; }
int plat_loop_send(struct plat *p, u32 uni, u16 svlan, u16 cvlan) { (void)p; (void)uni; (void)svlan; (void)cvlan; return PLAT_CANNOT; }
int plat_loop_cut(struct plat *p, u32 uni) { (void)p; (void)uni; return PLAT_CANNOT; }

/* ---- light ---- */
/* [3] one reading in the unit the header names. Failed is right where there is none: never 0, which is a reading */
int plat_light_get(struct plat *p, enum plat_light what, u16 *v) { (void)p; (void)what; (void)v; return PLAT_CANNOT; }
/* [5] where the chip begins to warn */
int plat_light_limits_set(struct plat *p, const struct plat_light_limits *l) { (void)p; (void)l; return PLAT_CANNOT; }
/* [3] the received light in words, for the log */
void plat_light_words(struct plat *p, char *out, u32 cap) { (void)p; (void)strlcpy(out, "not known", cap); }

/* ---- counters ---- */
/* [5] the numbers since the chip started (PLAT_SPAN_TOTAL); a chip that keeps no quarter hours fails the two other spans */
int plat_count_get(struct plat *p, enum plat_count of, u32 key, enum plat_span span, u64 *v)
{ (void)p; (void)of; (void)key; (void)span; (void)v; return PLAT_CANNOT; }

/* ---- time and sleep ---- */
/* [6] the OLT's time of day · a quarter hour begins · the power saving */
int plat_tod_set(struct plat *p, const struct plat_tod *t) { (void)p; (void)t; return PLAT_CANNOT; }
int plat_quarter_restart(struct plat *p) { (void)p; return PLAT_CANNOT; }
int plat_sleep_set(struct plat *p, const struct plat_sleep *s) { (void)p; (void)s; return PLAT_CANNOT; }

/* ---- the version, the last restart, the images ---- */
int plat_version_get(struct plat *p, char *out, u32 cap) { (void)p; (void)strlcpy(out, "template", cap); return 0; }
enum plat_why plat_restart_reason(struct plat *p) { (void)p; return PLAT_WHY_UNKNOWN; }
/* [6] the two firmware images of the module */
int plat_images(struct plat *p, struct plat_image img[2]) { (void)p; (void)img; return PLAT_CANNOT; }

/* ---- the forwarding: plat/plan/plat_plan.h ---- */
/* [4] make the hardware equal to `now`, and say of each object what became of it */
int plat_plan_apply(struct plat *p, const struct plat_plan *now, const struct plat_plan *was, const plat_key *unsure, u32 nunsure,
		    struct plat_outcome *o, u32 *n)
{
	(void)p; (void)now; (void)was; (void)unsure; (void)nunsure; (void)o; (void)n;
	return PLAT_CANNOT;
}
/* [6] the router watches a group, or no longer */
int plat_group_set(struct plat *p, const struct plat_group *g) { (void)p; (void)g; return PLAT_CANNOT; }
int plat_group_del(struct plat *p, const struct plat_group *g) { (void)p; (void)g; return PLAT_CANNOT; }
