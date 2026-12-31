/* SPDX-License-Identifier: GPL-2.0-only */
/* plat_soft.c — a platform without a chip: omcid as an ordinary program on a PC (src/omcid/omcid_plat.h). It is the example to
 * read before writing one for a chip (plat/template is the empty one): every function the header asks for stands here, in the header's order.
 *
 * It has no fibre and no OMCI channel: the test kit's wire (plat/kit/wire.c) stands in their place, and brings it lines of text as well: what a
 * chip would notice or knows, see soft_tell(); a frame, see soft_frame_in(). The forwarding is the plan omcid hands over (plat_plan_apply: soft_apply.c), and soft.c moves the frames by it.
 * The same lines, read from the file SOFT_FILE when the chip is opened, say what it is like: its serial number, its ports, its light.
 */
#include "omcid_plat.h"
#include "soft.h"
#include "soft_apply.h"
#include "io/io.h"
#include "kit/wire.h"
#include "mono/mono.h"
#include "str/str.h"
#include <stdio.h>
#include <string.h>

#define SOFT_FILE "/etc/omcid_soft.conf"
#define SOFT_PORTS 4u

struct plat {
	bool line_on, stopped;
	struct plat_signin signin;
	struct plat_caps caps;
	struct plat_id id;
	struct plat_ranging ranging;
	u16 light[PLAT_L_TEMP + 1]; u32 light_known;      /* a bit for each reading */
	struct { bool present, on, works; struct plat_link link; } port[SOFT_PORTS];
	struct soft_hw hw;                   /* what the chip has of the plan, */
	struct soft fw;                      /* and what moves the frames by it */
	struct { u8 eth[SOFT_FRAME], seen[SOFT_FRAME]; u32 len; bool up; u16 gem; } join;   /* the one omcid has been given */
	struct plat_group group[SOFT_GROUPS]; u32 ngroup;
};
static struct plat g_soft;

/* ================================================================================= what is told in words */
static int hex_bytes(const char *s, u8 *out, u32 n)
{
	for (u32 i = 0; i < n; i++, s += 2) {
		int hi = hex_digit(s[0]), lo = hi < 0 ? -1 : hex_digit(s[1]);
		if (lo < 0)
			return -1;
		out[i] = (u8)(hi << 4 | lo);
	}
	return *s ? -1 : 0;
}

/* ================================================================================= frames */
static plat_key router(const struct plat *p)
{
	for (u32 i = 0; i < p->hw.room.p.nend; i++)
		if (plat_key_kind(p->hw.room.end[i].key) == PLAT_K_ROUTER)
			return p->hw.room.end[i].key;
	return PLAT_NO_KEY;
}

/* what comes out: a line to the OLT's side, whatever end it leaves by. Taken to the CPU: omcid's next event */
struct in { struct plat *p; struct plat_event *e; };
static void out(void *user, const struct soft_out *o)
{
	static char t[2 * SOFT_FRAME + 64];
	const struct in *in = user;
	struct plat *p = in->p;
	struct plat_frame *f = &in->e->u.frame;
	if (!o->cpu) {
		(void)soft_text(&p->hw.room.p, o, t, sizeof t);
		wire_say(t);
		return;
	}
	memset(f, 0, sizeof *f);
	f->why = PLAT_FR_JOIN;
	f->from_router = p->join.up;
	f->vid = 4096;
	f->eth = p->join.seen;
	memcpy(p->join.eth, o->eth, o->len);
	p->join.len = o->len;
	if (p->join.up) {
		const u32 tpid = get_be16(o->eth + 12);
		if (tpid == 0x8100 || tpid == 0x88a8)
			f->vid = get_be16(o->eth + 14) & 0x0fffu;
		f->len = soft_join(&p->fw, o->to, o->eth, o->len, p->join.seen, &f->tags);
	} else {
		memcpy(p->join.seen, o->eth, o->len);
		f->len = o->len;
		while (f->tags < 3 && 16u + 4u * f->tags < f->len && (get_be16(f->eth + 12 + 4 * f->tags) == 0x8100 || get_be16(f->eth + 12 + 4 * f->tags) == 0x88a8))
			f->tags++;
	}
	if (f->len)
		in->e->ev = PLAT_EV_FRAME;
}

/* a line that is a frame:  up HEX = one of the router's  ·  down GEMPORT HEX = one of the OLT's. false: it is not one */
static bool soft_frame_in(struct plat *p, const char *line, struct plat_event *e)
{
	struct in in = { p, e };
	static u8 eth[SOFT_FRAME];
	const bool up = !strncmp(line, "up ", 3);
	const char *hex = up ? line + 3 : !strncmp(line, "down ", 5) ? strchr(line + 5, ' ') : NULL;
	unsigned id = 0;
	u32 n;
	if (!hex)
		return false;
	hex += !up;
	n = (u32)strlen(hex) / 2u;
	if (n > sizeof eth || (!up && sscanf(line, "down %u", &id) != 1) || hex_bytes(hex, eth, n) != 0)
		return false;
	p->fw.now_s = (u32)(mono_ms() / 1000u);
	p->join.up = up;
	p->join.gem = (u16)id;
	if (up)
		(void)soft_up(&p->fw, router(p), false, eth, n, out, &in);
	else
		(void)soft_down(&p->fw, (u16)id, false, eth, n, out, &in);
	return true;
}

/* one line. What happens by itself fills *e as well. -1: not a line this platform knows
 *     signin STATE                     the sign-in goes on to this state, 1 to 7 (5 = the OLT has admitted the module)
 *     alarm NUMBER 0|1                 an alarm of the light (enum plat_alarm) ends or begins
 *     link PORT MBPS                   the router's link, 0 = down
 *     works PORT 0|1                   a port ceases or begins to work
 *     loop PORT                        the test frame came back
 *     quarter                          a quarter hour of the counters ended
 *     serial 16 hex digits · password 20 hex digits
 *     port PORT                        the module has this router port
 *     tconts NUMBER · queues UP DOWN   what the module's own MIB shows (in SOFT_FILE: later the MIB is there); the queues of a T-CONT, of a port
 *     light KIND VALUE                 a reading (enum plat_light, its unit)
 *     ranging ONU-ID NANOSECONDS
 *     stopped                          the OLT's emergency stop holds
 *     chip refuse|full|fail|silent|twice|pause KEY TIMES
 *                                      how the next hand-overs go for that object of the plan (soft_apply.h); KEY as in the plan's text,
 *                                      "-" the whole call */
static int soft_tell(struct plat *p, const char *line, struct plat_event *e)
{
	static const char *const bad[SOFT_BAD_N] = { "refuse", "full", "fail", "silent", "twice", "pause" };
	char w[16] = "", a[40] = "", key[PLAN_KEY_TEXT] = "";
	unsigned v = 0, k = 0;
	if (soft_frame_in(p, line, e))
		return 0;
	if (sscanf(line, "chip %39s %39s %u", a, key, &v) == 3) {
		plat_key obj = PLAT_NO_KEY;
		while (k < SOFT_BAD_N && strcmp(a, bad[k]))
			k++;
		return k < SOFT_BAD_N && (!strcmp(key, "-") || plan_key_read(key, &obj)) && soft_bad(&p->hw, obj, (enum soft_bad)k, v) ? 0 : -1;
	}
	if (sscanf(line, "%15s %39s %u", w, a, &v) < 1)
		return -1;
	(void)sscanf(a, "%u", &k);
	if (!strcmp(w, "signin")) {
		p->signin = (struct plat_signin){ .state = k, .before = p->signin.state };
		e->ev = PLAT_EV_SIGNIN;
		e->u.signin = p->signin;
	} else if (!strcmp(w, "alarm")) {
		e->ev = PLAT_EV_ALARM;
		e->u.alarm.code = (enum plat_alarm)k;
		e->u.alarm.on = v != 0;
	} else if (!strcmp(w, "link") && k < SOFT_PORTS) {
		p->port[k].link = (struct plat_link){ .up = v != 0, .mbps = v };
		e->ev = PLAT_EV_LINK;
		e->u.link.port = (u8)k;
		e->u.link.l = p->port[k].link;
	} else if (!strcmp(w, "works") && k < SOFT_PORTS) {
		p->port[k].works = v != 0;
		e->ev = PLAT_EV_PORT;
		e->u.port.port = (u8)k;
		e->u.port.on = v != 0;
	} else if (!strcmp(w, "loop") && k < SOFT_PORTS) {
		e->ev = PLAT_EV_LOOP;
		e->u.loop.port = (u8)k;
	} else if (!strcmp(w, "quarter")) {
		e->ev = PLAT_EV_QUARTER;
	} else if (!strcmp(w, "serial")) {
		return hex_bytes(a, p->id.serial, sizeof p->id.serial);
	} else if (!strcmp(w, "password")) {
		return hex_bytes(a, p->id.password, sizeof p->id.password);
	} else if (!strcmp(w, "port") && k < SOFT_PORTS) {
		p->port[k].present = p->port[k].on = p->port[k].works = true;
		p->caps.router_ports = MAX(p->caps.router_ports, k + 1u);
	} else if (!strcmp(w, "tconts")) {
		p->caps.tconts = k;
	} else if (!strcmp(w, "queues")) {
		p->caps.queues_up = k;
		p->caps.queues_down = v;
	} else if (!strcmp(w, "light") && k < ARRAY_LEN(p->light)) {
		p->light[k] = (u16)v;
		p->light_known |= 1u << k;
	} else if (!strcmp(w, "ranging")) {
		p->ranging = (struct plat_ranging){ .onu_id = k, .response_ns = (u16)v };
	} else if (!strcmp(w, "stopped")) {
		p->stopped = true;
	} else {
		return -1;
	}
	return 0;
}

/* ================================================================================= before the chip is opened */
/* No setting outside omcid keeps this line down. */
int plat_line_held(void) { return PLAT_CANNOT; }
/* A program that ends leaves no light behind which could say goodbye. */
void plat_last_gasp_set(bool announce) { (void)announce; }
/* Every start of this program is a new module: the OLT of the one before serves nobody any more. */
enum plat_cycle plat_line_cycle(void) { return PLAT_CYCLE_WAS_OFF; }

/* ================================================================================= the chip */
int plat_open(struct plat **out, struct omci_ctx *ctx)
{
	struct plat *p = &g_soft;
	char text[4096], *line, *next;
	(void)ctx;                                      /* omcid's own; this platform asks nothing of it */
	memset(p, 0, sizeof *p);
	p->caps = (struct plat_caps){ .pon = PLAT_PON_GPON, .bridges = 8, .bridge_ports = 88, .mappers = 32, .vlan_rules = 64,
				      .tconts = 8, .queues_up = 8, .router_ports = 1, .queues_down = 8, .gem_ports = 64,
				      .queue_bytes_up = 1280u * 512u, .queue_bytes_down = 512u * 512u };
	plan_room_start(&p->hw.room);
	p->fw.p = &p->hw.room.p;
	if (io_read_file(SOFT_FILE, text, sizeof text) < 0)
		strcpy(text, "port 0\n");               /* no file: one router port, and nothing else is known */
	for (line = text; *line; line = next) {
		struct plat_event e;
		next = line + strcspn(line, "\n");
		if (*next)
			*next++ = 0;
		if (*line && *line != '#' && soft_tell(p, line, &e) != 0)
			fprintf(stderr, "%s: not understood: %s\n", SOFT_FILE, line);
	}
	*out = p;
	return 0;
}

void plat_close(struct plat *p) { (void)p; }

const struct plat_caps *plat_caps(const struct plat *p)
{
	return &p->caps;
}

/* Nothing has to be switched on. */
int plat_begin(struct plat *p, bool *stopped)
{
	*stopped = p->stopped;
	return 0;
}

/* A chip waits here until its transmitter is ready. This one always is. */
int plat_start(struct plat *p, struct plat_started *s)
{
	memset(s, 0, sizeof *s);
	if (p->line_on)
		return 0;
	s->from_ms = s->light_ms = s->line_ms = mono_ms();
	s->line_on = p->line_on = true;
	p->signin = (struct plat_signin){ .state = 1, .before = 0 };    /* O1: the line is on, and no OLT is there yet */
	return 0;
}

/* ================================================================================= the OMCI channel, and what happens by itself */
/* Nothing happens by itself: whatever does is a line of the wire's. */
u32 plat_fds(const struct plat *p, int fds[PLAT_FDS_MAX]) { (void)p; (void)fds; return 0; }
int plat_event(struct plat *p, int fd, struct plat_event *e) { (void)p; (void)fd; e->ev = PLAT_EV_NONE; return 0; }
int plat_kit_line(struct plat *p, const char *line, struct plat_event *e) { return soft_tell(p, line, e); }

u64 plat_tick(struct plat *p, u64 now_ms)
{
	(void)p; (void)now_ms;
	return 0;
}

/* Nobody is there to send to: the wire takes the messages before they come here. */
int plat_omci_send(struct plat *p, const u8 *msg, u32 len) { (void)p; (void)msg; (void)len; return PLAT_CANNOT; }

/* The joins: soft.c takes them. The router's search for an address is not copied. */
int plat_frame_want(struct plat *p, u32 kinds, bool on)
{
	if (kinds != 1u << PLAT_FR_JOIN)
		return PLAT_CANNOT;
	p->fw.take_joins = on;
	return 0;
}

int plat_frame_pass(struct plat *p)
{
	struct plat_event none = { .ev = PLAT_EV_NONE };
	struct in in = { p, &none };
	return p->join.up ? soft_up(&p->fw, router(p), true, p->join.eth, p->join.len, out, &in) < 0 ? PLAT_FAILED : 0
			  : soft_down(&p->fw, p->join.gem, true, p->join.eth, p->join.len, out, &in) < 0 ? PLAT_FAILED : 0;
}

/* Every section of a firmware image reaches omcid as a message. */
int  plat_sections_keep(struct plat *p, bool keep) { (void)p; (void)keep; return PLAT_CANNOT; }
long plat_sections_read(struct plat *p, u8 *window, u32 cap) { (void)p; (void)window; (void)cap; return PLAT_CANNOT; }
int  plat_sections_put(struct plat *p, const u8 *window, u32 len) { (void)p; (void)window; (void)len; return PLAT_CANNOT; }

/* ================================================================================= sign-in and identity */
int plat_id_set(struct plat *p, u32 which, const struct plat_id *id)
{
	if (which & PLAT_ID_SERIAL)
		memcpy(p->id.serial, id->serial, sizeof p->id.serial);
	if (which & PLAT_ID_PASSWORD)
		memcpy(p->id.password, id->password, sizeof p->id.password);
	return 0;
}

int plat_id_get(struct plat *p, u32 which, struct plat_id *id)
{
	memset(id, 0, sizeof *id);
	if (which & PLAT_ID_SERIAL)
		memcpy(id->serial, p->id.serial, sizeof id->serial);
	if (which & PLAT_ID_PASSWORD)
		memcpy(id->password, p->id.password, sizeof id->password);
	return 0;
}

/* No router reads this module over I2C. */
int plat_eeprom_get(struct plat *p, u32 page, u16 at, u8 *buf, u16 len)
{
	(void)p; (void)page; (void)at; (void)buf; (void)len;
	return PLAT_CANNOT;
}

int plat_line_set(struct plat *p, bool on)
{
	if (p->line_on != on)
		p->signin = (struct plat_signin){ .state = on ? 1 : 0, .before = p->signin.state };
	p->line_on = on;
	return 0;
}

int plat_line_get(struct plat *p, bool *on) { *on = p->line_on; return 0; }
int plat_signin_get(struct plat *p, struct plat_signin *s) { *s = p->signin; return 0; }
int plat_ranging_get(struct plat *p, struct plat_ranging *r) { *r = p->ranging; return 0; }

/* ================================================================================= the router's ports */
/* The MIB's Ethernet UNIs are the ports in their order. omcid asks for the port first and for whether it is there later: a UNI the
 * module has no port for has a number all the same, and is left out of what the OLT is shown. */
int plat_port_of(const struct plat *p, u32 uni, u8 *port)
{
	(void)p;
	if (uni >= SOFT_PORTS)
		return PLAT_CANNOT;
	*port = (u8)uni;
	return 0;
}

int plat_port_present(struct plat *p, u32 uni) { return uni < SOFT_PORTS && p->port[uni].present; }
int plat_port_set(struct plat *p, u32 uni, const struct plat_port *want) { (void)p; (void)want; return uni < SOFT_PORTS ? 0 : PLAT_CANNOT; }
int plat_port_drop(struct plat *p, u32 uni) { (void)p; return uni < SOFT_PORTS ? 0 : PLAT_CANNOT; }
int plat_host_port_on(struct plat *p) { p->port[0].on = true; return 0; }

int plat_port_on(struct plat *p, u32 uni, bool on, struct plat_link *l)
{
	if (uni >= SOFT_PORTS)
		return PLAT_CANNOT;
	if (p->port[uni].on != on) {
		p->port[uni].on = on;
		return 0;
	}
	*l = p->port[uni].link;
	return 1;
}

/* The forwarding does not ask the port whether its frames may pass. */
int plat_port_pass(struct plat *p, u32 uni, enum plat_pass what) { (void)p; (void)what; return uni < SOFT_PORTS ? 0 : PLAT_CANNOT; }

int plat_port_works(struct plat *p, u32 uni, bool *works)
{
	if (uni >= SOFT_PORTS)
		return PLAT_CANNOT;
	*works = p->port[uni].present && p->port[uni].works;
	return 0;
}

int plat_port_type(struct plat *p, u32 uni, u8 *type)
{
	if (uni >= SOFT_PORTS)
		return PLAT_CANNOT;
	*type = p->port[uni].present ? 47 : 0;          /* 47: 10 / 100 / 1000BASE-T */
	return 0;
}

int plat_port_auth_off(struct plat *p, u32 uni) { (void)p; (void)uni; return 0; }

/* The loop test: nothing goes out, so nothing comes back. */
int plat_loop_init(struct plat *p) { (void)p; return 0; }
int plat_loop_watch(struct plat *p, u32 uni, bool on, bool cut) { (void)p; (void)uni; (void)on; (void)cut; return 0; }
int plat_loop_send(struct plat *p, u32 uni, u16 svlan, u16 cvlan) { (void)p; (void)uni; (void)svlan; (void)cvlan; return 0; }
int plat_loop_cut(struct plat *p, u32 uni) { (void)p; (void)uni; return 0; }

/* ================================================================================= light */
/* What nobody has told: no light either way, and no sensor to read the rest from. */
int plat_light_get(struct plat *p, enum plat_light what, u16 *v)
{
	if (p->light_known >> what & 1u)
		*v = p->light[what];
	else if (what <= PLAT_L_TX_UW)
		*v = 0x8000;
	else
		return PLAT_CANNOT;
	return 0;
}

int plat_light_limits_set(struct plat *p, const struct plat_light_limits *l) { (void)p; (void)l; return 0; }
void plat_light_words(struct plat *p, char *out, u32 cap) { (void)p; snprintf(out, cap, "no transceiver"); }

/* ================================================================================= counters */
/* Nothing is counted: every number is 0, in every span. */
int plat_count_get(struct plat *p, enum plat_count of, u32 key, enum plat_span span, u64 *v)
{
	static const u8 n[] = { [PLAT_CT_PORT] = PLAT_PORT_N, [PLAT_CT_GEM] = PLAT_GEM_N, [PLAT_CT_GEM_DROPS] = 1, [PLAT_CT_FEC] = PLAT_FEC_N,
				[PLAT_CT_SLEEP] = PLAT_SLEEP_N };
	(void)p; (void)key; (void)span;
	memset(v, 0, n[of] * sizeof v[0]);
	return 0;
}

/* ================================================================================= time and sleep */
int plat_tod_set(struct plat *p, const struct plat_tod *t) { (void)p; (void)t; return 0; }
int plat_quarter_restart(struct plat *p) { (void)p; return 0; }
int plat_sleep_set(struct plat *p, const struct plat_sleep *s) { (void)p; (void)s; return 0; }

/* ================================================================================= the version, the last restart */
int plat_version_get(struct plat *p, char *out, u32 cap) { (void)p; snprintf(out, cap, "soft"); return 0; }
enum plat_why plat_restart_reason(struct plat *p) { (void)p; return PLAT_WHY_UNKNOWN; }
/* No image of its own: omcid finds those of U-Boot's environment where the root it runs in has one. */
int plat_images(struct plat *p, struct plat_image img[2]) { (void)p; (void)img; return PLAT_CANNOT; }

/* ================================================================================= the plan */
int plat_plan_apply(struct plat *p, const struct plat_plan *now, const struct plat_plan *was, const plat_key *unsure, u32 nunsure,
		    struct plat_outcome *o, u32 *n)
{
	return soft_apply(&p->hw, now, was, unsure, nunsure, o, n);
}

/* A group is watched by the address its frames have (RFC 1112, RFC 2464); its VLAN and its sources are not looked at. */
static void groups_told(struct plat *p)
{
	p->fw.ngroup = p->ngroup;
	for (u32 i = 0; i < p->ngroup; i++) {
		const struct plat_group *g = &p->group[i];
		u8 *m = p->fw.group[i];
		if (g->v6) {
			m[0] = m[1] = 0x33;
			memcpy(m + 2, g->addr + 12, 4);
		} else {
			m[0] = 1;
			m[1] = 0;
			m[2] = 0x5e;
			m[3] = g->addr[1] & 0x7fu;
			m[4] = g->addr[2];
			m[5] = g->addr[3];
		}
	}
}

static u32 group_at(const struct plat *p, const struct plat_group *g)
{
	u32 i = 0;
	while (i < p->ngroup && (p->group[i].vid != g->vid || p->group[i].v6 != g->v6 || memcmp(p->group[i].addr, g->addr, sizeof g->addr)))
		i++;
	return i;
}

int plat_group_set(struct plat *p, const struct plat_group *g)
{
	const u32 i = group_at(p, g);
	if (i >= SOFT_GROUPS)
		return PLAT_FULL;
	p->group[i] = *g;
	p->group[i].src = NULL;                 /* omcid's */
	p->ngroup = MAX(p->ngroup, i + 1);
	groups_told(p);
	return 0;
}

int plat_group_del(struct plat *p, const struct plat_group *g)
{
	const u32 i = group_at(p, g);
	if (i < p->ngroup) {
		p->group[i] = p->group[--p->ngroup];
		groups_told(p);
	}
	return 0;
}
