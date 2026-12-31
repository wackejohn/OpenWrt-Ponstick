/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_plat.h — what a chip gives omcid, outside the forwarding: the OMCI channel, the events, the line and the identity it signs
 * in with. A platform is a directory plat/<name>/ that defines every function here; one is linked in. The first is plat/falcon.
 *
 * All calls come from omcid's one thread. A platform copies what it wants to keep and gives nothing to free. Where a function says no
 * other, it answers one of the four words below, and what it was to fill in is left as it was unless that is PLAT_OK. A driver's own error
 * numbers stay in the platform: there "the driver said no" becomes PLAT_FAILED, and what the number says goes into the platform's log.
 * PLAT_CANNOT is an answer every function but plat_open, plat_begin and plat_start may give for ever: what the OLT sets is then kept and reads
 * back, and is not carried out. A reading that cannot be had is one attribute the OLT is not answered; the others are.
 * Units are G.988's where OMCI has one, numbers are the CPU's own, never the wire's.
 */
#ifndef OMCID_PLAT_H
#define OMCID_PLAT_H

#include "base/base.h"

struct plat;       /* the platform's own */
struct omci_ctx;   /* omcid's own */

enum { PLAT_OK = 0, PLAT_CANNOT = -1 /* this chip never can */, PLAT_FULL = -2 /* no room now */, PLAT_FAILED = -3 /* the driver said no */ };
/* the answer to something the OLT set, as omcid takes it */
static inline int plat_took(int rc) { return rc == PLAT_CANNOT ? PLAT_OK : rc; }

/* ---- before the chip is opened ---- */
/* the chip keeps the line down whatever plat_line_set says (a setting outside omcid): 1 yes · 0 no · PLAT_CANNOT: it has no such thing */
int  plat_line_held(void);
/* a restart of the module says goodbye to the OLT, or not. Called at every change of the setting, also with nothing changed */
void plat_last_gasp_set(bool announce);
/* omcid was started again, the chip still serves the OLT of the one before: a line that is on goes off for 200 ms at least and
 * comes on again, so that the OLT sets everything up anew. A line that is off is left alone; none is ever left off */
enum plat_cycle {
	PLAT_CYCLE_DONE = 1,
	PLAT_CYCLE_WAS_OFF,        /* the line is off: nothing done */
	PLAT_CYCLE_UNREADABLE,     /* it cannot be told: nothing done */
	PLAT_CYCLE_STAYED_ON,      /* it could not be switched off */
	PLAT_CYCLE_LEFT_OFF,       /* it could not be switched on again */
	PLAT_CYCLE_NO_CHIP,        /* the chip cannot be asked */
};
enum plat_cycle plat_line_cycle(void);

/* ---- the chip ---- */
enum plat_pon { PLAT_PON_GPON, PLAT_PON_XGPON, PLAT_PON_XGSPON };    /* 2.5 / 1.25 · 10 / 2.5 · 10 / 10 Gbit/s */
struct plat_caps {
	enum plat_pon pon;
	u32 bridges, bridge_ports;              /* and how many ports the bridges have together. None of the numbers here is 0 */
	u32 mappers;                            /* 802.1p mappers */
	u32 vlan_rules;                         /* the rules of a VLAN table, for one way */
	/* What the module's own MIB shows an OLT (omcid_modmib.c), which is not what the chip could do: it may show fewer, never more. T-CONTs
	 * and router ports are 67 together at the most */
	u32 tconts, queues_up;                  /* 1 to 64; and how many queues each has */
	u32 router_ports, queues_down;          /* 1 to 4: plat_port_of knows each; and the same */
	u32 gem_ports;
	u32 queue_bytes_up, queue_bytes_down;   /* the length of a queue. OMCI has no word for more than 3 MiB: it reads as that */
	/* two ways of the first chip's module that its OLTs know; a new platform leaves both false */
	bool reading_fails_get;                 /* a reading that cannot be had: the OLT's whole Get is refused, not that attribute alone */
	bool id_at_boot;                        /* the serial number and the password are in the chip before omcid starts */
};
/* opens the chip: *p is what every call below is given. ctx is for a platform that omcid drives entity by entity (Falcon); every other
 * ignores it */
int  plat_open(struct plat **p, struct omci_ctx *ctx);
void plat_close(struct plat *p);                                  /* the line and the forwarding stay as they are */
const struct plat_caps *plat_caps(const struct plat *p);

/* Every MIB build, the start's and a re-registration's, stands between these two.
 * plat_begin: the events and the OMCI channel are on from here. *stopped = the OLT's emergency stop holds (it outlives a restart).
 * plat_start: what the chip needs once before it carries traffic, then the line on as soon as the transmitter can answer an OLT. The
 *   line is on already: only what a new MIB needs */
struct plat_started {
	bool line_on;                           /* this call switched the line on */
	u32  late_s;                            /* the transmitter was not ready within so many seconds: not waited for any longer; 0 = it was */
	u64  from_ms, light_ms, line_ms;        /* monotonic: the wait for it began and ended, the line went on */
};
int  plat_begin(struct plat *p, bool *stopped);
int  plat_start(struct plat *p, struct plat_started *s);

/* ---- the OMCI channel, and what happens by itself ---- */
enum plat_ev {
	PLAT_EV_NONE = 0,          /* something omcid has no use for */
	PLAT_EV_OMCI,
	PLAT_EV_SIGNIN,
	PLAT_EV_ALARM,
	PLAT_EV_LINK,              /* the router's link came up or went down */
	PLAT_EV_PORT,              /* a router port began or ceased to work */
	PLAT_EV_LOOP,              /* a router port received the test frame it had sent */
	PLAT_EV_QUARTER,           /* a quarter hour of the counters ended */
	PLAT_EV_FRAME,             /* a frame that was taken to the CPU: plat_frame_want */
};
enum plat_alarm {
	PLAT_AL_RX_LOW, PLAT_AL_RX_HIGH, PLAT_AL_TX_LOW, PLAT_AL_TX_HIGH, PLAT_AL_BIAS,    /* the light and the laser's current */
	PLAT_AL_TEMP_WARN, PLAT_AL_TEMP_HIGH, PLAT_AL_SIGNAL_FAIL, PLAT_AL_SIGNAL_DEGRADE,
};
struct plat_signin { u32 state, before; };                 /* 1 to 7 = O1 to O7, 0 = the line is off; the one before it */
struct plat_link   { bool up, half; u32 mbps; };           /* mbps 0: not known */
enum plat_fr {
	PLAT_FR_OTHER,             /* no kind that was asked for: omcid counts it */
	PLAT_FR_OWN,               /* not the line's: the module's own system sent it to where these frames come from. omcid counts it */
	PLAT_FR_JOIN,              /* IGMP or MLD. It went no further: plat_frame_pass */
	PLAT_FR_DHCP,              /* DHCP; PPPoE discovery. A copy: the frame itself went on */
	PLAT_FR_PPPOE,
};
struct plat_frame {
	enum plat_fr why;
	bool from_router;          /* else from the OLT */
	u8   port;                 /* the router port it came in at, as the events number it */
	u16  vid;                  /* the VLAN the router gave it, its outer one; 4096 = none */
	u8   tags;                 /* the VLAN tags in `eth`, 0 to 3; 255 = the chip cannot tell */
	const u8 *eth; u32 len;    /* one of the router's: as its VLAN rules towards the OLT leave it; one of the OLT's: as it came */
};
struct plat_event {
	enum plat_ev ev;
	union {
		struct { const u8 *msg; u32 len; } omci;   /* the message, its check value behind it or not; good until the next plat_event */
		struct plat_signin signin;
		struct { enum plat_alarm code; bool on; } alarm;
		struct { u8 port; struct plat_link l; } link;
		struct { u8 port; bool on; } port;
		struct { u8 port; } loop;
		struct plat_frame frame;                   /* its bytes too are good until the next plat_event */
	} u;
};
#define PLAT_FDS_MAX 4u
/* what to wait on for reading: their number. The first one carries the OMCI messages */
u32  plat_fds(const struct plat *p, int fds[PLAT_FDS_MAX]);
/* the next event of a descriptor that is readable, or of plat_tick (fd -1): 1 = e holds one · 0 = no more for now · PLAT_FAILED */
int  plat_event(struct plat *p, int fd, struct plat_event *e);
/* what the platform does as time passes: called at every turn of omcid's loop (now: monotonic). -> when it is to be called again at the
 * latest, 0 = nothing is due */
u64  plat_tick(struct plat *p, u64 now_ms);
/* a whole message without its check value: PLAT_OK = on its way. (omci_tx is what omcid calls: it also counts and records) */
int  plat_omci_send(struct plat *p, const u8 *msg, u32 len);

/* the kinds of frames (1 << PLAT_FR_JOIN, _DHCP, _PPPOE) to take from now on, or no longer. The joins are asked for once, when the line
 * may be up already, and for good; the two others for minutes at a time. PLAT_CANNOT: not on this chip as it is set up · PLAT_FAILED: may be
 * asked again */
int  plat_frame_want(struct plat *p, u32 kinds, bool on);
/* the join of the last PLAT_EV_FRAME goes on to where it was going, as it came */
int  plat_frame_pass(struct plat *p);

/* a firmware image from the OLT: a chip may keep the sections that want no answer by itself and hand over a window of them at the
 * one that does. PLAT_CANNOT: every section reaches omcid as a message */
int  plat_sections_keep(struct plat *p, bool keep);
long plat_sections_read(struct plat *p, u8 *window, u32 cap);              /* the bytes of the last window; < 0, a word of the four: none */
int  plat_sections_put(struct plat *p, const u8 *window, u32 len);         /* a window as if the OLT had sent it: a test from the command line */

/* ---- sign-in and identity ---- */
/* the platform never logs any of these */
struct plat_id {
	u8 serial[8];
	u8 password[10];           /* G-PON */
	u8 registration[36];       /* the 10 Gbit/s kinds; zeros on G-PON */
};
enum { PLAT_ID_SERIAL = 1u << 0, PLAT_ID_PASSWORD = 1u << 1 };
/* used from the next sign-in on. omcid hands over what the settings say before it builds the MIB, where plat_id_get answers something else
 * (not at its start where the capabilities say id_at_boot) */
int  plat_id_set(struct plat *p, u32 which, const struct plat_id *id);
int  plat_id_get(struct plat *p, u32 which, struct plat_id *id);           /* zeros where it fails */
/* the bytes the router reads at the module's I2C addresses (page 0 = A0h, 1 = A2h; SFF-8472): where the module was given an identity */
int  plat_eeprom_get(struct plat *p, u32 page, u16 at, u8 *buf, u16 len);
int  plat_line_set(struct plat *p, bool on);
int  plat_line_get(struct plat *p, bool *on);
int  plat_signin_get(struct plat *p, struct plat_signin *s);
struct plat_ranging { u32 onu_id; u16 response_ns; };
int  plat_ranging_get(struct plat *p, struct plat_ranging *r);             /* what the OLT gave and measured at the sign-in */

/* ---- the router's ports ---- */
#define PLAT_UNIS_MAX 16u          /* omcid asks for no UNI beyond these */
/* the port behind the MIB's Ethernet UNI number `uni` (from 0), as the events number it; not PLAT_OK: there is no such UNI, and none after it */
int  plat_port_of(const struct plat *p, u32 uni, u8 *port);
/* the module has this port: 1, 0. One it has not stays out of the MIB upload */
int  plat_port_present(struct plat *p, u32 uni);
/* the numbers of ME 11: attributes 1 (0 = any), 3 (0 = whatever both ends can) and 4 (0 none, 3 = the router's frames come back) */
struct plat_port { u8 type, rate, loop; u16 frame_max; bool pppoe_only; };
int  plat_port_set(struct plat *p, u32 uni, const struct plat_port *want);   /* all of it or nothing */
int  plat_port_drop(struct plat *p, u32 uni);                      /* the UNI left the MIB: off, but for the port that leads to the module itself */
int  plat_host_port_on(struct plat *p);                            /* that port, whatever switched it off: omcid ends */
/* the port's link, on or off: PLAT_OK = switched · 1 = it was so already, *l is its link */
int  plat_port_on(struct plat *p, u32 uni, bool on, struct plat_link *l);
/* whose frames the port takes, its link being as it is */
enum plat_pass { PLAT_PASS_NONE, PLAT_PASS_MODULE /* the module's own: its web page */, PLAT_PASS_ALL };
int  plat_port_pass(struct plat *p, u32 uni, enum plat_pass what);
int  plat_port_works(struct plat *p, u32 uni, bool *works);
int  plat_port_type(struct plat *p, u32 uni, u8 *type);            /* the plug-in unit type (G.988 table 9.1.5-1) of its speed, 0 = none */
int  plat_port_auth_off(struct plat *p, u32 uni);                  /* its frames pass without 802.1X */
/* the loop test (ME 65528): a frame goes out of a port, and comes back where the router's side is a loop (PLAT_EV_LOOP) */
int  plat_loop_init(struct plat *p);
int  plat_loop_watch(struct plat *p, u32 uni, bool on, bool cut);  /* cut: the OLT wants a port with a loop switched off */
int  plat_loop_send(struct plat *p, u32 uni, u16 svlan, u16 cvlan);
int  plat_loop_cut(struct plat *p, u32 uni);                       /* that port off, until plat_port_on */

/* ---- light ---- */
/* one reading, in ANI-G's own numbers: the powers in 0.002 dB over 1 mW, or over 1 uW as its Test wants them, 0x8000 = none; 20 mV; 2 uA;
 * 1/256 degC */
enum plat_light { PLAT_L_RX, PLAT_L_TX, PLAT_L_RX_UW, PLAT_L_TX_UW, PLAT_L_VOLT, PLAT_L_BIAS, PLAT_L_TEMP };
int  plat_light_get(struct plat *p, enum plat_light what, u16 *v);
/* where PLAT_EV_ALARM begins: all of it, at every change of one */
struct plat_light_limits {
	u8  rx_low, rx_high;             /* -0.5 dB over 1 mW a step, 255 = the chip's own */
	u8  tx_low, tx_high;             /* signed, 0.5 dB over 1 mW a step, 0x81 = the chip's own */
	u8  fail_exp, degrade_exp;       /* 10^-n bit errors */
	u16 gem_block;                   /* not light, but set in the same breath: the bytes a buffer report to the OLT counts in */
};
int  plat_light_limits_set(struct plat *p, const struct plat_light_limits *l);
/* the received light in the chip's own words, for one line of the log */
void plat_light_words(struct plat *p, char *out, u32 cap);

/* ---- counters ---- */
/* the numbers of one kind for one object; reading them clears nothing. One the chip has not is 0 */
enum plat_count {
	PLAT_CT_PORT,              /* key: the UNI. rx = from the router */
	PLAT_CT_GEM,               /* key: the GEM port id, as in the plan (struct plat_gem). rx = from the OLT */
	PLAT_CT_GEM_DROPS,         /* key 0, as the two below: one number, the frames thrown away on their way out of GEM */
	PLAT_CT_FEC,
	PLAT_CT_SLEEP,
};
/* since the chip started · in the quarter hour that runs · in the one before (PLAT_EV_QUARTER). A chip that keeps no quarter hours answers
 * PLAT_CANNOT to the last two; omcid does not make them from the totals yet, and its 15-minute classes then fail */
enum plat_span { PLAT_SPAN_TOTAL, PLAT_SPAN_NOW, PLAT_SPAN_LAST };
enum {
	PLAT_PORT_RX_FRAMES, PLAT_PORT_RX_BYTES, PLAT_PORT_RX_BC, PLAT_PORT_RX_MC, PLAT_PORT_RX_SHORT, PLAT_PORT_RX_LONG,
	PLAT_PORT_RX_64,           /* and 65, 128, 256, 512, 1024 up */
	PLAT_PORT_RX_FRAGMENT = PLAT_PORT_RX_64 + 6, PLAT_PORT_RX_CRC, PLAT_PORT_RX_ALIGN, PLAT_PORT_RX_NO_BUFFER, PLAT_PORT_RX_ERROR,
	PLAT_PORT_RX_NOT_PPPOE,    /* thrown away by struct plat_port's pppoe_only */
	PLAT_PORT_TX_FRAMES, PLAT_PORT_TX_BYTES, PLAT_PORT_TX_BC, PLAT_PORT_TX_MC, PLAT_PORT_TX_LONG,
	PLAT_PORT_TX_64,           /* likewise */
	PLAT_PORT_TX_DROPPED = PLAT_PORT_TX_64 + 6, PLAT_PORT_TX_NO_BUFFER, PLAT_PORT_TX_ERROR,
	PLAT_PORT_COL_ONE, PLAT_PORT_COL_MANY, PLAT_PORT_COL_LATE, PLAT_PORT_COL_GIVEN_UP, PLAT_PORT_DEFERRED, PLAT_PORT_NO_CARRIER, PLAT_PORT_SQE,
	PLAT_PORT_N
};
enum { PLAT_GEM_RX_FRAMES, PLAT_GEM_RX_BYTES, PLAT_GEM_TX_FRAMES, PLAT_GEM_TX_BYTES, PLAT_GEM_LOST, PLAT_GEM_N };
enum { PLAT_FEC_BYTES_CORRECTED, PLAT_FEC_WORDS_CORRECTED, PLAT_FEC_WORDS_LOST, PLAT_FEC_WORDS, PLAT_FEC_SECONDS, PLAT_FEC_N };
enum { PLAT_SLEEP_DOZE, PLAT_SLEEP_CYCLIC, PLAT_SLEEP_N };         /* the time spent, us */
/* v has room for the kind's numbers and is left as it was where the reading fails */
int  plat_count_get(struct plat *p, enum plat_count of, u32 key, enum plat_span span, u64 *v);

/* ---- time and sleep ---- */
struct plat_tod { u32 superframe; u64 sec; u32 nsec; };            /* the time of day at which that superframe begins */
int  plat_tod_set(struct plat *p, const struct plat_tod *t);
int  plat_quarter_restart(struct plat *p);                         /* a quarter hour of the counters begins now (Synchronize time) */
/* ME 336's own numbers, in 125 us. mode 0 = never sleep */
struct plat_sleep { u8 mode; u32 max_sleep, max_rx_off, min_aware; u16 min_held; u32 ext[2]; };
int  plat_sleep_set(struct plat *p, const struct plat_sleep *s);

/* ---- the version, the last restart ---- */
int  plat_version_get(struct plat *p, char *out, u32 cap);         /* the driver's, for the command line */
enum plat_why { PLAT_WHY_UNKNOWN = 0, PLAT_WHY_POWER, PLAT_WHY_WATCHDOG, PLAT_WHY_ASKED };   /* asked: by software. Any other: unknown */
enum plat_why plat_restart_reason(struct plat *p);
/* the module's two firmware images, read once at the start: an OLT asks for them (ME 7). `running`: this one runs · `chosen`: the next start
 * takes it. Any other answer: omcid looks into U-Boot's environment and /proc/mtd, by the names Peter-Pon gives the images there. Without
 * those (no variable committed_image, or no /proc/mtd): PLAT_CANNOT = image 0 runs and the other one is empty · PLAT_FAILED = omcid does not start. omcid writes no image, ever */
struct plat_image { bool running, chosen, valid; char version[15]; };
int  plat_images(struct plat *p, struct plat_image img[2]);

#endif
