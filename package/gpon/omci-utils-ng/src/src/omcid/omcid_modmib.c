/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_modmib.c — the module's own MIB as text (omcid_modmib.h). A line is a class, an instance and its attributes in their order; what a line leaves
 * out at its end is 0 (GPON > MIB compares what it states with what the OLT made of it); "?" in front: the module has it, the OLT is not shown it.
 *
 * The numbers of the instances are the module's own choice, but for G.988's: the top bit of a queue says which way it goes, its related
 * port names the T-CONT or the UNI, a cardholder's second byte is its slot. */
#include "omcid_modmib.h"
#include "omcid_equip.h"   /* OMCID_PQ_SCALE_OWN */
#include "omcid_plat.h"
#include "str/str.h"
#include <string.h>

/* Where the two port types differ and no number explains it. They contradict each other, and an OLT has seen both for years: leave them.
 *   schedulers   what ONU2-G says there are: 64 beside a PPTP, where the MIB holds 10; beside a VEIP the true number
 *   ani_type     the fibre card's type (G.988 table 9.1.5-1): 249 is 2.5 Gbit/s both ways, 248 is 2.5 down and 1.25 up, which this line is
 * The equipment id and the cards' vendor give way to the module's identity (omcid_me_equip.c). */
static const struct shown {
	const char *equipment;
	u16 product;
	u8  schedulers, ani_type;
	const char *ani_vendor, *uni_vendor;
	u16 uni_card;
	u8  uni_type;
} SHOWN[] = {
	[OMCID_MODMIB_PPTP] = { "MA5671A-G1", 0xcc, 64, 249, "HWTC", "HWTC", 0xff01, 47 },
	[OMCID_MODMIB_VEIP] = { "MA5671B", 0, 0, 248, "SPSP", "ALCL", 0x0101, 48 },
};

enum omcid_modmib omcid_modmib_of(const char *path)
{
	if (path && str_eq(path, OMCID_MODMIB_DIR OMCID_MODMIB_PPTP_INI))
		return OMCID_MODMIB_PPTP;
	return path && str_eq(path, OMCID_MODMIB_DIR OMCID_MODMIB_VEIP_INI) ? OMCID_MODMIB_VEIP : OMCID_MODMIB_FILE;
}

/* the schedulers' numbers: 0xff00 up for the T-CONTs, 0xff42 down for the ports, 0xff43. The module's own port is number 4 of omcid's */
#define TCONTS_MAX 64u
#define PORTS_MAX 4u
#define SCHEDULERS_MAX 67u

/* a cardholder and the card in it */
static void card(strbuf *o, u32 id, u32 type, u32 ports, const char *vendor)
{
	sb_printf(o, "5 0x%04x %u %u 0 \"%20s\" \"%20s\" 0 0 0 0\n", id, type, type, "", "");
	sb_printf(o, "6 0x%04x %u %u \"%8s\" \"%14s\" %s 0 1 0 \"%20s\" 0 0 0 0 0\n", id, type, ports, "", "", vendor, "");
}

/* a priority queue. Its four drop thresholds are one: its length, in units of ONU2-G's scale factor */
static void queue(strbuf *o, u32 id, u32 port, u32 sched, u32 bytes, u32 marking)
{
	const u32 v = MIN((bytes + OMCID_PQ_SCALE_OWN - 1u) / OMCID_PQ_SCALE_OWN, 0xffffu);
	sb_printf(o, "277 0x%04x 1 0 0 60000 0xffff 0x%08x 0x%04x 1 1 0 0xffff 0xffff ", id, port, sched);
	for (u32 i = 0; i < 4u; i++)
		sb_printf(o, "\\x%02x\\x%02x", v >> 8 & 0xffu, v & 0xffu);
	sb_printf(o, " \\0\\0 15 %u\n", marking);
}

u32 omcid_modmib_text(const struct plat_caps *c, enum omcid_modmib which, char *out, u32 cap)
{
	const bool veip = which == OMCID_MODMIB_VEIP;
	const struct shown *w = &SHOWN[veip];
	const u32 schedulers = 1u + c->router_ports + c->tconts;
	strbuf o;
	if (!c->tconts || c->tconts > TCONTS_MAX || !c->router_ports || c->router_ports > PORTS_MAX || c->tconts + c->router_ports > SCHEDULERS_MAX)
		return 0;
	sb_init(&o, out, cap);
	sb_puts(&o, "# the module's own MIB, made by omcid (src/omcid/omcid_modmib.c)\n");
	/* the ONT: ONU-G, ONU2-G, ONU data, sleep, the two images, remote debug, OLT-G */
	sb_puts(&o, "256 0 HWTC CC4.A 00000000 2 0 0 0 0\n");
	sb_printf(&o, "257 0 %s 0xa0 %u 1 1 %u %u 1 %u 0 0x7f 0 24 %u\n", w->equipment, w->product, c->tconts * c->queues_up,
		  MAX(w->schedulers, schedulers), c->gem_ports, OMCID_PQ_SCALE_OWN);
	sb_puts(&o, "2 0 0\n336 0 3 0 0 0 0 0 0 0\n7 0\n7 1\n");
	sb_printf(&o, "158 0 0 \"%25s\"\n131 0 \"%4s\" \"%20s\" \"%14s\"\n", "", "", "", "");
	/* the fibre's side: its card, ANI-G; then the schedulers of the way down, one for each port and one above them */
	card(&o, 0x0180, w->ani_type, 1, w->ani_vendor);
	sb_printf(&o, "263 0x8001 1 %u 48 0 0 5 9 0 0 0 0xff 0xff 0 0 0x81 0x81\n278 0xff43 0 0 1 0\n", c->tconts);
	for (u32 p = 0; p < c->router_ports; p++)
		sb_printf(&o, "278 0x%04x 0 0xff43 1 0\n", 0xff42u - p);
	/* the router's side */
	for (u32 p = 1; p <= c->router_ports; p++) {
		sb_printf(&o, "%s11 0x%04x 0 0 0 0 0 1 0 2000 0 0xffff 0 0 0 0 0\n", veip ? "? " : "", 0x0100u + p);
		if (veip)
			sb_printf(&o, "329 0x%04x 0 0 \\0 0 0xffff\n", 0x0100u + p);
	}
	card(&o, w->uni_card, w->uni_type, c->router_ports, w->uni_vendor);
	for (u32 p = 1; !veip && p <= c->router_ports; p++)
		sb_printf(&o, "264 0x%04x 0 0 0 0\n", 0x0100u + p);
	for (u32 p = 0; p < c->router_ports; p++)
		for (u32 q = 0; q < c->queues_down; q++)
			queue(&o, 0x0080u + p * c->queues_down + q, (0x0101u + p) << 16 | q, 0xff42u - p, c->queue_bytes_down, 3);
	/* the way up: the T-CONTs, a scheduler for each, their queues */
	for (u32 t = 0; t < c->tconts; t++)
		sb_printf(&o, "262 0x%04x 0xff 1 2\n", 0x8000u + t);
	for (u32 t = 0; t < c->tconts; t++)
		sb_printf(&o, "278 0x%04x 0x%04x 0 2 0\n", 0xff00u + t, 0x8000u + t);
	for (u32 t = 0; t < c->tconts; t++)
		for (u32 q = 0; q < c->queues_up; q++)
			queue(&o, 0x8000u + t * c->queues_up + q, (0x8000u + t) << 16 | q, 0xff00u + t, c->queue_bytes_up, 1);
#define CTC_CAP  "65529 0 CTC 0 0 0\n"
#define CTC_LOID "65530 0 CTC \\0 \\0 0\n"
	/* power shedding, the port map, the extension package, the IP host; two entities of China Telecom's; the IPv6 host */
	sb_puts(&o, "133 0 0 7200 0 600 0 0 0 0 0 0\n297 0 0 \\0 \\0 \\0 \\0 \\0 \\0 \\0 \\0\n160 0\n134 0\n");
	sb_puts(&o, veip ? CTC_CAP CTC_LOID "347 1\n" : CTC_LOID CTC_CAP);
	return sb_ok(&o) ? o.len : 0;
}
