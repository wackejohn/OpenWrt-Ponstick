/* SPDX-License-Identifier: GPL-2.0-only */
/* kit.c — THE TEST KIT: it plays the operator's side of a made-up line (line.txt beside this file) to omcid on a platform, and says stage by
 * stage of PORTING.md what the platform does already:
 *
 *     kit [--dir DIR] OMCID LINE.TXT      starts OMCID (a build/plat/<name>/omcid_wire) in an empty root of its own, made below DIR
 *     kit --stay [--dir DIR] OMCID LINE.TXT   the same, and omcid goes on until Enter is pressed, or the kit is ended where there is no
 *                                         keyboard: look into it with --cli
 *     kit --own [--dir DIR] OMCID LINE.TXT    OMCID is a build/plat/<name>/omcid: the messages of stage 2, and those alone, through the platform's
 *                                         own channel (kit_fibre() in wire.h)
 *     kit --here LINE.TXT                 on the module: an omcid_wire that somebody started runs there already
 *     kit --cli [ROOT] 'COMMAND'          one line of omcid's command line, to the omcid that runs in ROOT ("/" when it is not said)
 *
 * exit 0: whatever could be looked at is as expected (a stage that is not there yet is no fault) · 1: something differs · 2: omcid did not run
 * · 3: usage
 *
 * LINE.TXT, a line each, "#" begins a comment. Numbers as in C, HEX with blanks wherever they help a reader:
 *     stage N TEXT                        what the lines from here on belong to
 *     create|delete|set|get CLASS INSTANCE [HEX] [= RESULT [HEX]]     an OMCI message (create: the attributes set by it, in their order; set, get: the
 *                                         mask, then the values) and its answer: the result, 0 when nothing is said, then the values' first bytes
 *     readings CLASS INSTANCE MASK1 MASK2 a Get of both: MASK1 has to be answered. MASK2 are readings a platform may not have: each that is
 *                                         missing is named in the answer (result 9), and takes no other with it
 *     reset                               MIB reset
 *     upload                              the whole MIB is asked for · shown CLASS INSTANCE: that entity was in it
 *     plan FILE                           the plan omcid makes of all that is the one in FILE (beside LINE.TXT)
 *     frame PORT TAGS -> PORT TAGS        what the platform's forwarding does with a frame. PORT: router, gem NUMBER · TAGS: untagged, vlan VID ...
 *     frame PORT TAGS -> nothing          (the outer first) · for a group's: its address behind the tags
 *     join GROUP                          the router asks for a channel: the platform is told to watch it, and the join goes on
 */
#include "../plan/plat_plan.h"
#include "crc32/crc32.h"
#include "io/io.h"
#include "json/json.h"
#include "mono/mono.h"
#include "str/str.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define STAGES 7u
static struct stage {
	char name[48], note[400];
	u32 good, bad;                          /* what was compared */
	u32 cannot;                             /* what the platform has not yet */
} S[STAGES];
static u32 g_at;                                /* the stage of the line that is played */
static int g_wire = -1, g_log = -1, g_out = -1; /* the wire · /dev/log of omcid's root · where its lines are kept */
static pid_t g_omcid;
static char g_dir[512];                         /* where LINE.TXT is */
static const char *g_plan = "plan.json";        /* where the last plan is left, for a reader and for plan_soft --show */
static u16 g_tci = 1;
static bool g_no_tv;                            /* the platform cannot do TV yet: frames of a group say nothing */
static bool g_own;                              /* through the platform's own channel */
static u32 g_silent;                            /* messages without an answer, one after the other */
static u32 g_shown[4096], g_nshown;

/* what a reader of the last table is to know of a stage */
static void note(u32 k, const char *between, const char *t)
{
	const size_t n = strlen(S[k].note);
	snprintf(S[k].note + n, sizeof S[k].note - n, "%s%s", n ? between : "", t);
}
static void cannot(u32 k, const char *t) { S[k].cannot++; note(k, " · ", t); }

static void bad(const char *what, const char *want, const char *got)
{
	S[g_at].bad++;
	printf("    DIFFERS  %s\n             expected: %s\n             got:      %s\n", what, want, got);
}
static void check(const char *what, const char *want, const char *got)
{
	if (strcmp(want, got))
		bad(what, want, got);
	else
		S[g_at].good++;
}

/* ================================================================================= omcid in a root of its own */
static void put(const char *path, const char *text)
{
	const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0 || io_write_str(fd, text) < 0) {
		fprintf(stderr, "kit: %s cannot be written\n", path);
		exit(2);
	}
	(void)close(fd);
}
static int sock(const char *name)
{
	const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	(void)unlink(name);
	if (fd < 0 || io_unix_bind(fd, name) != 0) {
		fprintf(stderr, "kit: the socket %s cannot be made\n", name);
		exit(2);
	}
	return fd;
}

/* a new directory below `below`, and the kit in it. `last` leads to it */
static void lay(const char *below)
{
	static const char *const dirs[] = { "dev", "tmp", "tmp/log", "var", "var/run", "var/lock", "etc", "etc/config" };
	char d[400];
	snprintf(d, sizeof d, "%s/run.XXXXXX", below);
	if (!mkdtemp(d) || chdir(below) != 0) {
		fprintf(stderr, "kit: no directory below %s: %s\n", below, strerror(errno));
		exit(2);
	}
	(void)unlink("last");
	(void)!symlink(strrchr(d, '/') + 1, "last");
	(void)!chdir("last");
	for (u32 i = 0; i < ARRAY_LEN(dirs); i++)
		(void)mkdir(dirs[i], 0755);
	put("dev/null", "");
	/* the owner's settings: a serial number, as a real module's file has it, and nothing else */
	put("etc/config/gpon", "config gpon 'onu'\n\toption nSerial 'GPON24882488'\n");
	g_log = sock("dev/log");
	g_out = open("log", O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
	printf("omcid's root: %s\n", d);
}

static _Noreturn void run(int prog, char *name)
{
	char *const argv[] = { name, NULL }, *const envp[] = { NULL };
	char map[64];
	const unsigned uid = (unsigned)getuid(), gid = (unsigned)getgid();
	if (unshare(CLONE_NEWNET | (uid ? CLONE_NEWUSER : 0)) == 0 && uid) {    /* no network of this machine's, and the right to a root of one's own */
		put("/proc/self/setgroups", "deny");
		snprintf(map, sizeof map, "0 %u 1", uid);
		put("/proc/self/uid_map", map);
		snprintf(map, sizeof map, "0 %u 1", gid);
		put("/proc/self/gid_map", map);
	}
	(void)prctl(PR_SET_PDEATHSIG, SIGKILL);         /* it does not outlive the kit */
	if (chroot(".") != 0) {
		fprintf(stderr, "kit: this system does not let you give a program a root of its own: run the same with sudo\n");
		_exit(2);
	}
	(void)!chdir("/");
	(void)syscall(SYS_execveat, prog, "", argv, envp, 0x1000 /* AT_EMPTY_PATH */);
	fprintf(stderr, "kit: %s does not start: %s (is it linked statically?)\n", name, strerror(errno));
	_exit(2);
}

/* what omcid wrote to its log since the last look */
static void log_take(void)
{
	char t[2048];
	ssize_t n;
	while (g_log >= 0 && (n = recv(g_log, t, sizeof t - 1u, MSG_DONTWAIT)) > 0) {
		const char *m = strchr(t, ']');         /* "<30>Dec 29 10:00:00 omcid[7]: text" */
		t[n] = 0;
		dprintf(g_out, "%s\n", m && m[1] == ':' ? m + 3 : t);
	}
}
static bool omcid_runs(void) { return !g_omcid || waitpid(g_omcid, NULL, WNOHANG) == 0; }
static _Noreturn void gone(const char *when)
{
	log_take();
	printf("\nomcid ended %s. Its last lines are in the file `log` of its root\n", when);
	exit(2);
}

/* ================================================================================= the wire */
/* the next datagram that is an OMCI message (omci) or a line; its length, 0: none within ms */
static u32 hear(bool omci, u8 *b, u32 cap, u32 ms)
{
	const u64 until = mono_ms() + ms;
	for (;;) {
		struct pollfd f[2] = { { g_wire, POLLIN, 0 }, { g_log, POLLIN, 0 } };
		const u64 now = mono_ms();
		ssize_t n;
		if (now >= until || poll(f, g_log >= 0 ? 2 : 1, (int)MIN(until - now, 200u)) < 0)
			return 0;
		log_take();
		if (!(f[0].revents & POLLIN)) {
			if (!omcid_runs())
				gone("while the kit waited for it");
			continue;
		}
		b[0] = 'o';
		n = recv(g_wire, b + g_own, cap - 2u, 0);
		if (n <= 0)
			continue;
		if (g_own && n != 40 && n != 44 && (n != 48 || get_be32(b + 45) != crc32_aal5(b + 1, 44))) {
			static bool said;
			if (!said)
				bad("a message the platform sent", "40 or 44 bytes, or 48 with the right check value", n == 48 ? "48, and the check value is wrong" : "another length");
			said = true;
		}
		n += g_own;
		b[n] = 0;
		if ((b[0] == 'o' && strncmp((char *)b, "out ", 4)) == omci)
			return (u32)n;
	}
}

/* one line of the kit's, and what comes back in front of the "." -> true. false: the platform cannot. `said`: a line each */
static bool ask(const char *line, char *said, u32 cap)
{
	static u8 b[4400];
	strbuf s;
	sb_init(&s, said, cap);
	(void)send(g_wire, line, strlen(line), 0);
	while (hear(false, b, sizeof b, 5000)) {
		if (str_eq((char *)b, "."))
			return true;
		if (str_eq((char *)b, "cannot"))
			return false;
		sb_puts(&s, (char *)b);
		sb_putc(&s, '\n');
	}
	sb_puts(&s, "no answer within 5 seconds\n");
	return true;
}

/* an OMCI message of 32 bytes -> the 32 bytes of its answer; false: none */
static bool omci(u8 action, u16 cls, u16 inst, const u8 in[32], u8 back[32])
{
	u8 m[49] = "o", a[2200];
	const u16 tci = g_tci++;
	set_be16(m + 1, tci);
	m[3] = 0x40 | action;                   /* an answer is wanted */
	m[4] = 0x0a;                            /* the baseline form */
	set_be16(m + 5, cls);
	set_be16(m + 7, inst);
	memcpy(m + 9, in, 32);
	m[44] = 0x28;
	set_be32(m + 45, crc32_aal5(m + 1, 44));
	(void)send(g_wire, m + g_own, g_own ? 48 : 45, 0);
	while (hear(true, a, sizeof a, 5000))
		if (get_be16(a + 1) == tci && (a[3] & 0x20)) {
			memcpy(back, a + 9, 32);
			g_silent = 0;
			return true;
		}
	if (++g_silent == 2) {
		printf("\nomcid does not answer any more. It has one thread: a function of the platform that waits, or a plat_event that never answers 0,\n"
		       "stops all of it. The file `log` of its root has its last lines\n");
		if (g_omcid)
			(void)kill(g_omcid, SIGKILL);
		exit(2);
	}
	return false;
}

/* ================================================================================= the line */
/* hex with blanks, up to the end or to a '=' -> its bytes; *t behind them */
static u32 hex(char **t, u8 *b, u32 cap)
{
	u32 n = 0;
	for (char *c = *t; ; c++) {
		if (*c == ' ' || *c == '\t')
			continue;
		*t = c;
		if (hex_digit(c[0]) < 0 || hex_digit(c[1]) < 0 || n >= cap)
			return n;
		b[n++] = (u8)(hex_digit(c[0]) << 4 | hex_digit(c[1]));
		c++;
	}
}
static const char *text(const u8 *b, u32 n)
{
	static char t[2][140];
	static u32 k;
	strbuf s;
	k ^= 1u;
	sb_init(&s, t[k], sizeof t[k]);
	sb_puthex(&s, b, n);
	return t[k];
}

static void message(const char *line, u8 action, char *t)
{
	static const char *const results[] = { "done", "processing error", "not supported", "parameter error", "unknown class", "unknown instance", "busy", "instance exists", "?", "attribute refused" };
	u8 in[32] = { 0 }, back[32] = { 0 }, want[32];
	u32 res = 0, n;
	char *e, a[80], b[80];
	const u16 cls = (u16)strtoul(t, &e, 0), inst = (u16)strtoul(e, &e, 0);
	(void)hex(&e, in, sizeof in);
	if (*e == '=')
		res = (u32)strtoul(e + 1, &e, 0);
	n = hex(&e, want, sizeof want);
	if (!omci(action, cls, inst, in, back)) {
		bad(line, "an answer", "none within 5 seconds");
		return;
	}
	if (back[0] != res) {
		snprintf(a, sizeof a, "result %u (%s)", res, res < ARRAY_LEN(results) ? results[res] : "?");
		snprintf(b, sizeof b, "result %u (%s)", back[0], back[0] < ARRAY_LEN(results) ? results[back[0]] : "?");
		bad(line, a, b);
		return;
	}
	check(line, text(want, n), text(back + (action == 9 ? 3 : 1), n));      /* (a Get's values stand behind the mask) */
}

static void readings(const char *line, char *t)
{
	u8 in[32] = { 0 }, back[32] = { 0 };
	char *e, got[80];
	const u16 cls = (u16)strtoul(t, &e, 0), inst = (u16)strtoul(e, &e, 0), must = (u16)strtoul(e, &e, 16), may = (u16)strtoul(e, &e, 16);
	u32 have, not;
	set_be16(in, must | may);
	if (!omci(9, cls, inst, in, back)) {
		bad(line, "an answer", "none within 5 seconds");
		return;
	}
	have = get_be16(back + 1);
	not = back[0] ? get_be16(back + 30) : 0;
	if ((back[0] == 0 || back[0] == 9) && (have & must) == must && !(not & ~(u32)may) && (have | not) == (u32)(must | may)) {
		S[g_at].good++;
		return;
	}
	snprintf(got, sizeof got, "result %u, answered %04x, not answered %04x", back[0], have, not);
	bad(line, "every attribute answered, or named as one that is not", got);
}

static void upload(const char *line)
{
	u8 in[32] = { 0 }, back[32] = { 0 };
	u32 n;
	g_nshown = 0;
	if (!omci(13, 2, 0, in, back)) {
		bad(line, "an answer", "none within 5 seconds");
		return;
	}
	n = get_be16(back);
	for (u32 i = 0; i < n; i++) {
		set_be16(in, i);
		if (!omci(14, 2, 0, in, back)) {
			bad(line, "an answer to every part", "one was left out");
			return;
		}
		if (g_nshown < ARRAY_LEN(g_shown))
			g_shown[g_nshown++] = get_be32(back);
	}
	S[g_at].good++;
	printf("    the module's own MIB: %u parts\n", n);
}
static void shown(const char *line, char *t)
{
	char *e;
	const u32 cls = (u32)strtoul(t, &e, 0), id = cls << 16 | (u32)strtoul(e, NULL, 0);
	for (u32 i = 0; i < g_nshown; i++)
		if (g_shown[i] == id) {
			S[g_at].good++;
			return;
		}
	bad(line, "in the upload", "not there");
}

/* ---- frames ---- */
static const u8 g_router[6] = { 2, 0, 0, 0, 0, 1 }, g_gateway[6] = { 2, 0, 0, 0, 0, 2 };
static bool group4(const char *t, u8 ip[4])
{
	unsigned a[4];
	if (sscanf(t, "%u.%u.%u.%u", &a[0], &a[1], &a[2], &a[3]) != 4)
		return false;
	for (u32 i = 0; i < 4; i++)
		ip[i] = (u8)a[i];
	return true;
}

/* "router|gem N TAGS [GROUP]" -> the port as the wire names it, the frame */
static u32 frame(char *t, char port[24], u8 *b, bool igmp)
{
	static const u8 none[4];
	const bool up = !strncmp(t, "router", 6);
	u8 ip[4] = { 0 }, *p = b + 12, *h;
	u32 sum = 0;
	char *e = t + 6;
	if (!up)
		(void)strtoul(t + 4, &e, 0);
	snprintf(port, 24, "%.*s", (int)(e - t), t);
	memcpy(b + 6, up ? g_router : g_gateway, 6);
	for (char *w = strtok(e, " \t"); w; w = strtok(NULL, " \t")) {
		if (!strcmp(w, "vlan") && (w = strtok(NULL, " \t")) != NULL) {
			set_be16(p, 0x8100);
			set_be16(p + 2, strtoul(w, NULL, 0));
			p += 4;
		} else if (strcmp(w, "untagged")) {
			(void)group4(w, ip);
		}
	}
	if (memcmp(ip, none, 4)) {
		const u8 mac[6] = { 1, 0, 0x5e, ip[1] & 0x7f, ip[2], ip[3] };
		memcpy(b, mac, 6);
	} else {
		memcpy(b, up ? g_gateway : g_router, 6);
	}
	/* an IPv4 packet: UDP, or an IGMPv2 join */
	set_be16(p, 0x0800);
	h = p + 2;
	memset(h, 0, 64);
	h[0] = igmp ? 0x46 : 0x45;
	h[3] = igmp ? 32 : 48;
	h[8] = igmp ? 1 : 64;
	h[9] = igmp ? 2 : 17;
	h[12] = 10; h[15] = up ? 1 : 2;
	h[16] = 10; h[19] = up ? 2 : 1;
	if (memcmp(ip, none, 4))
		memcpy(h + 16, ip, 4);
	if (igmp) {
		h[20] = 0x94; h[21] = 4;
		h[24] = 0x16;
		memcpy(h + 28, ip, 4);
		for (u32 i = 24; i < 32; i += 2)
			sum += get_be16(h + i);
		set_be16(h + 26, ~(sum + (sum >> 16)) & 0xffffu);
	}
	sum = 0;
	for (u32 i = 0; i < 4u * (h[0] & 15u); i += 2)
		sum += get_be16(h + i);
	sum = (sum & 0xffff) + (sum >> 16);
	set_be16(h + 10, ~(sum + (sum >> 16)) & 0xffffu);
	return (u32)(h - b) + 48u;
}

/* "out gem 1000 0 0x8000 HEX" -> "gem 1000 vlan 100" */
static void frame_words(char *line, char *to, u32 cap, const u8 *sent, u32 nsent)
{
	static u8 b[2048];
	char *w[8] = { 0 }, *h;
	u32 k = 0, n, at = 12, was = 12;
	strbuf s;
	for (char *x = strtok(line, " "); x && k < ARRAY_LEN(w); x = strtok(NULL, " "))
		w[k++] = x;
	sb_init(&s, to, cap);
	if (k < 4 || strcmp(w[0], "out")) {
		sb_printf(&s, "a line the kit cannot read: %s", line);
		return;
	}
	h = w[k - 1];
	n = hex(&h, b, sizeof b);
	sb_printf(&s, "%s", w[1]);
	if (!strcmp(w[1], "gem"))
		sb_printf(&s, " %s", w[2]);
	for (; at + 4 <= n && (get_be16(b + at) == 0x8100 || get_be16(b + at) == 0x88a8); at += 4)
		sb_printf(&s, " vlan %u", get_be16(b + at + 2) & 0x0fffu);
	if (at == 12)
		sb_puts(&s, " untagged");
	while (was + 4 <= nsent && get_be16(sent + was) == 0x8100)
		was += 4;
	if (n - at != nsent - was || memcmp(b, sent, 12) || memcmp(b + at, sent + was, n - at))
		sb_puts(&s, ", and more than its tags was changed");
}

static void forward(const char *line, char *t)
{
	static char said[16384], got[1024];
	static u8 b[256];
	char port[24], q[640], want[128], *to = strstr(t, "->"), *save;
	u8 ip[4];
	u32 n;
	strbuf s;
	if (!to) {
		bad(line, "a ->", "none");
		return;
	}
	*to = 0;
	to += 2;
	to += strspn(to, " \t");
	n = frame(t, port, b, false);
	if (g_no_tv && b[0] == 1)
		return;
	/* the group's address says nothing about the way out */
	snprintf(want, sizeof want, "%s", to);
	for (char *x = strrchr(want, ' '); x && group4(x + 1, ip); x = strrchr(want, ' '))
		*x = 0;
	sb_init(&s, q, sizeof q);
	sb_printf(&s, "%s ", !strcmp(port, "router") ? "up" : "down");
	if (strcmp(port, "router"))
		sb_printf(&s, "%s ", port + 4);
	sb_puthex(&s, b, n);
	if (!ask(q, said, sizeof said)) {
		if (!strstr(S[g_at].note, "frames"))
			note(g_at, " · ", "frames were not looked at: the platform does not say what it does with one (plat/kit/wire.h)");
		return;
	}
	sb_init(&s, got, sizeof got);
	for (char *l = strtok_r(said, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
		char w[256];
		frame_words(l, w, sizeof w, b, n);
		sb_printf(&s, "%s%s", s.len ? " + " : "", w);
	}
	check(line, want, s.len ? got : "nothing");
}

/* that no channel came so far was no merit then */
static void no_tv(const char *t)
{
	g_no_tv = true;
	S[g_at].good = 0;
	cannot(g_at, t);
}

static void joined(const char *line, char *t)
{
	static char said[4096];
	static u8 b[4400];
	char in[64], port[24], q[640], want[64], got[128] = "";
	bool pass = false, set = false;
	u8 ip[4] = { 0 };
	strbuf s;
	u32 n;
	(void)group4(t, ip);
	snprintf(in, sizeof in, "router untagged %u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
	n = frame(in, port, b, true);
	sb_init(&s, q, sizeof q);
	sb_puts(&s, "join 4096 ");
	sb_puthex(&s, b, n);
	if (!ask(q, said, sizeof said)) {
		no_tv("joins do not reach omcid (plat_frame_want)");
		return;
	}
	/* (omcid acts on the join after the wire's ".") */
	while (!(pass && set) && hear(false, b, sizeof b, 2000)) {
		pass |= str_eq((char *)b, "pass");
		if (str_startswith((char *)b, "group set ")) {
			if (strstr((char *)b, " failed -1")) {          /* PLAT_CANNOT */
				no_tv("a channel is not watched (plat_group_set)");
				return;
			}
			set = true;
			(void)strlcpy(got, (char *)b, sizeof got);
			got[strcspn(got, "v") ? strcspn(got, "v") - 1 : 0] = strstr((char *)b, " failed ") ? '!' : 0;
		}
	}
	snprintf(want, sizeof want, "group set %s", text(ip, 4));
	check(line, want, set ? got : "no group was set");
	check(line, "the join goes on to the OLT", pass ? "the join goes on to the OLT" : "it was kept");
}

/* ---- the plan ---- */
/* a plan's text with every key's number taken out (a number counts what the run has seen), read */
static bool plan_of(struct plan_room *r, struct jv v)
{
	static char t[1u << 19];
	u32 n = 0;
	for (u32 i = 0; i < v.n && n + 2 < sizeof t; i++) {
		t[n++] = v.p[i];
		if (v.p[i] != '#')
			continue;
		t[n++] = '1';
		while (i + 1 < v.n && v.p[i + 1] >= '0' && v.p[i + 1] <= '9')
			i++;
	}
	return v.n && plan_read(r, t, n) == 0;
}
static const void *object(const struct plan_room *r, u32 i, plat_key *key)
{
	static struct plat_queue q;
	const void *o = plan_object(&r->p, i, key);
	if (o && plat_key_kind(*key) == PLAT_K_QUEUE) {         /* how long a queue is, is the platform's own number (struct plat_caps) */
		q = *(const struct plat_queue *)o;
		memset(&q.green, 0, sizeof q.green);
		memset(&q.yellow, 0, sizeof q.yellow);
		return &q;
	}
	return o;
}

static long file(const char *path, char *b, u32 cap)
{
	const long n = io_read_file(path, b, cap);
	if (n < 0)
		b[0] = 0;
	return n;
}

static void plan(const char *line, const char *name, const char *plans)
{
	const bool here = !g_omcid;
	static struct plan_room want, got;
	static char a[1u << 18], b[8u << 20];
	char path[700], k[PLAN_KEY_TEXT];
	struct jv doc, odd, v, none;
	struct jit it;
	const char *last;
	plat_key key;
	long n;
	mono_sleep_ms(1500);                                    /* a plan is made when the OLT has been quiet for a moment */
	log_take();
	n = file(plans, b, sizeof b);
	for (last = b + MAX(n - 1, 0); last > b && last[-1] != '\n'; last--)
		;
	doc = jv_at(last, b + MAX(n, 0));
	if (n <= 0 || !jv_get(doc, "doc", &v) || !plan_of(&got, v)) {
		bad(line, "a plan", "omcid made none");
		return;
	}
	{
		const int fd = open(g_plan, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
		if (fd >= 0) {
			(void)io_write_all(fd, v.p, v.n);
			(void)close(fd);
		}
	}
	snprintf(path, sizeof path, "%s/%s", g_dir, name);
	n = file(path, a, sizeof a);
	if (n <= 0 || !plan_of(&want, jv_at(a, a + n))) {
		bad(line, path, "it cannot be read");
		return;
	}
	for (u32 i = 0; plan_object(&want.p, i, &key); i++) {
		const void *x = NULL, *w = object(&want, i, &key);
		struct plat_queue q;
		plat_key mine = 0;
		if (plat_key_kind(key) == PLAT_K_QUEUE) {
			q = *(const struct plat_queue *)w;
			w = &q;
		}
		for (u32 j = 0; plan_object(&got.p, j, &mine); j++)
			if (mine == key) {
				x = object(&got, j, &mine);
				break;
			}
		if (!x)
			bad(plan_key_text(key, k), "in the plan", "not there");
		else if (!plan_same(key, w, x))
			bad(plan_key_text(key, k), "as in the file", here ? "not the same: compare it with /tmp/plan.json" : "not the same: compare it with plan.json in omcid's root");
		else
			S[g_at].good++;
	}
	for (u32 i = 0; plan_object(&got.p, i, &key); i++)
		if (!plan_find(&want.p, key))
			bad(plan_key_text(key, k), "not in the plan", "it is there");
	/* what the platform made of it */
	if (jv_get_s64(doc, "rc", 0) != 0) {
		snprintf(path, sizeof path, jv_get_s64(doc, "rc", 0) == PLAT_CANNOT ? "the platform forwards nothing yet (plat_plan_apply)" :
			 "the platform failed to take the plan (plat_plan_apply answered %d)", (int)jv_get_s64(doc, "rc", 0));
		cannot(g_at, path);
		return;
	}
	n = (long)(jv_get_s64(doc, "refused", 0) + jv_get_s64(doc, "not_known", 0));
	S[g_at].cannot += n != 0;
	snprintf(path, sizeof path, "of the plan's objects the platform has %d in force, %d refused, %d not known", (int)jv_get_s64(doc, "in_force", 0),
		 (int)jv_get_s64(doc, "refused", 0), (int)jv_get_s64(doc, "not_known", 0));
	note(g_at, " · ", path);
	if (jv_get(doc, "odd", &odd) && jit_start(odd, &it))
		while (jit_next(&it, &none, &v))
			printf("    the platform: %.*s\n", (int)(v.n - 2), v.p + 1);
}

/* ================================================================================= what the platform can read already */
static void facts(void)
{
	static const struct { const char *name; u8 stage; } what[] = {
		{ "line", 3 }, { "sign-in", 3 }, { "identity", 3 }, { "ranging", 3 }, { "light_rx", 3 }, { "light_tx", 3 }, { "voltage", 3 }, { "bias", 3 },
		{ "temperature", 3 }, { "port", 4 }, { "port_type", 4 }, { "port_count", 5 }, { "gem_count", 5 }, { "port_quarter", 5 }, { "images", 6 } };
	static char said[4096];
	char name[32], *save;
	int rc, at;
	if (!ask("facts", said, sizeof said))
		return;
	printf("\nwhat the platform answers when it is asked\n");
	for (char *l = strtok_r(said, "\n", &save); l; l = strtok_r(NULL, "\n", &save))
		for (u32 i = 0; sscanf(l, "fact %31s %d %n", name, &rc, &at) == 2 && i < ARRAY_LEN(what); i++) {
			struct stage *s = &S[what[i].stage];
			if (strcmp(name, what[i].name))
				continue;
			printf("    [%u] %-14s %s\n", what[i].stage, name, rc == 0 ? l + at : rc == PLAT_CANNOT ? "-" : "it failed");
			if (rc == 0) {
				s->good += what[i].stage == 3 || what[i].stage == 5;
				continue;
			}
			s->cannot++;
			if (what[i].stage == 3 || what[i].stage == 5) {
				if (!s->note[0])
					note(what[i].stage, "", "not there: ");
				note(what[i].stage, s->note[strlen(s->note) - 1] == ' ' ? "" : ", ", name);
			}
		}
}

static void play(FILE *f, const char *plans)
{
	static char line[1024], t[1024];
	while (fgets(line, sizeof line, f)) {
		static const struct { const char *verb; u8 action; } acts[] = { { "create", 4 }, { "delete", 6 }, { "set", 8 }, { "get", 9 } };
		char *verb, *rest;
		line[strcspn(line, "#\n")] = 0;
		for (size_t n = strlen(line); n && (line[n - 1] == ' ' || line[n - 1] == '\t'); n--)
			line[n - 1] = 0;
		(void)strlcpy(t, line, sizeof t);
		verb = t + strspn(t, " \t");
		if (!*verb)
			continue;
		rest = verb + strcspn(verb, " \t");
		if (*rest)
			*rest++ = 0;
		rest += strspn(rest, " \t");
		if (!strcmp(verb, "stage")) {
			char *e;
			g_at = MIN((u32)strtoul(rest, &e, 0), STAGES - 1u);
			if (g_own && g_at > 2)
				return;                 /* what is behind it is not asked through an OMCI channel */
			(void)strlcpy(S[g_at].name, e + strspn(e, " \t"), sizeof S[g_at].name);
			printf("\nstage %u  %s\n", g_at, S[g_at].name);
			continue;
		}
		for (u32 i = 0; i < ARRAY_LEN(acts) && verb; i++)
			if (!strcmp(verb, acts[i].verb)) {
				message(line, acts[i].action, rest);
				verb = NULL;
			}
		if (!verb)
			continue;
		if (!strcmp(verb, "readings")) {
			readings(line, rest);
		} else if (!strcmp(verb, "reset")) {
			char all[] = "2 0";
			message(line, 15, all);
		} else if (!strcmp(verb, "upload")) {
			upload(line);
		} else if (!strcmp(verb, "shown")) {
			shown(line, rest);
		} else if (!strcmp(verb, "plan")) {
			plan(line, rest, plans);
		} else if (!strcmp(verb, "frame")) {
			forward(line, rest);
		} else if (!strcmp(verb, "join")) {
			joined(line, rest);
		} else {
			bad(line, "a line of the kit's", "not understood");
		}
	}
}

/* omcid's own command line: sysglue/plain_glue.c answers with one JSON object */
static int cli(const char *root, const char *line)
{
	static char a[1u << 20], text[1u << 20];
	const char *name;
	char next[32];
	struct jv doc, v;
	int fd, rc = 1;
	if (chdir(root) != 0) {
		fprintf(stderr, "kit: %s: %s\n", root, strerror(errno));
		return 3;
	}
	/* omcid answers to this name as IT sees it: from "/" of its root, wherever it was started */
	name = strcmp(root, "/") ? "tmp/kit_cli.sock" : "/tmp/kit_cli.sock";
	fd = sock(name);
	if (io_unix_connect(fd, "var/run/omcid_cli.sock") != 0) {
		fprintf(stderr, "kit: no omcid runs in %s\n", root);
		rc = 2;
	} else {
		for (s64 more = -1; more; line = next) {
			u32 n = 0;
			ssize_t got = 0;
			if (send(fd, line, strlen(line), 0) >= 0)
				while (n + 1u < sizeof a && !(n && a[n - 1] == '\n') && io_poll_one(fd, POLLIN, mono_ms() + 5000u) > 0 &&
				       (got = recv(fd, a + n, sizeof a - n, 0)) > 0)
					n += (u32)got;
			if (!n || a[n - 1] != '\n') {
				fprintf(stderr, "kit: omcid does not answer\n");
				rc = 1;
				break;
			}
			doc = jv_at(a, a + n);
			if (jv_get(doc, "text", &v) && jv_str(v, text, sizeof text))
				fputs(text, stdout);
			else
				printf("%.*s", (int)n - 1, a);
			rc = jv_get(doc, "ok", &v) && jv_is(v, 't') ? 0 : 1;
			more = jv_get_s64(doc, "more", 0);
			snprintf(next, sizeof next, "more %lld", (long long)more);
		}
		printf("\n");
	}
	(void)unlink(name);
	return rc;
}

int main(int argc, char **argv)
{
	const bool here = argc == 3 && !strcmp(argv[1], "--here");
	bool stay = false;
	const char *below = "/tmp", *plans = here ? "/var/run/omcid_plan.jsonl" : "var/run/omcid_plan.jsonl";
	int i = 1, prog, fibre, faults = 0;
	const char *line;
	char *slash;
	FILE *f;
	setvbuf(stdout, NULL, _IOLBF, 0);
	if ((argc == 3 || argc == 4) && !strcmp(argv[1], "--cli"))
		return cli(argc == 4 ? argv[2] : "/", argv[argc - 1]);
	for (; !here && i < argc && argv[i][0] == '-'; i++)
		if (!strcmp(argv[i], "--stay"))
			stay = true;
		else if (!strcmp(argv[i], "--own"))
			g_own = true;
		else if (!strcmp(argv[i], "--dir") && i + 1 < argc)
			below = argv[++i];
		else
			argc = 0;
	if (!here && argc != i + 2) {
		fprintf(stderr, "usage: kit [--stay | --own] [--dir DIR] OMCID LINE.TXT  ·  kit --here LINE.TXT  ·  kit --cli [ROOT] 'COMMAND'\n");
		return 3;
	}
	f = fopen(argv[argc - 1], "re");
	if (!f || !realpath(argv[argc - 1], g_dir)) {
		fprintf(stderr, "kit: %s: %s\n", argv[argc - 1], strerror(errno));
		return 3;
	}
	slash = strrchr(g_dir, '/');
	*slash = 0;
	if (here)
		g_plan = "/tmp/plan.json";
	if (!here) {
		prog = open(argv[i], O_RDONLY | O_CLOEXEC);
		if (prog < 0) {
			fprintf(stderr, "kit: %s: %s\n", argv[i], strerror(errno));
			return 3;
		}
		lay(below);
		fibre = sock("var/run/omcid_fibre_olt.sock");   /* (kit_fibre() connects to it, whether it is used or not) */
		if (g_own)
			g_wire = fibre;
		fflush(stdout);
		g_omcid = fork();
		if (g_omcid == 0)
			run(prog, argv[i]);
		(void)close(prog);
	}
	if (!g_own)
		g_wire = sock(here ? "/var/run/omcid_olt.sock" : "var/run/omcid_olt.sock");
	line = here ? "/var/run/omcid_line.sock" : g_own ? "var/run/omcid_fibre.sock" : "var/run/omcid_line.sock";
	for (u64 until = mono_ms() + 10000u; io_unix_connect(g_wire, line) != 0; mono_sleep_ms(20)) {
		log_take();
		if (!omcid_runs())
			gone("before it was ready");
		if (mono_ms() > until) {
			printf(g_own ? "the platform did not open kit_fibre() (plat/kit/wire.h) within 10 seconds\n" : "no omcid_wire opened %s within 10 seconds\n", line);
			if (g_omcid)
				(void)kill(g_omcid, SIGKILL);
			return 2;
		}
	}
	(void)strlcpy(S[1].name, "omcid starts on the platform", sizeof S[1].name);
	S[1].good = 1;
	printf("\nstage 1  %s\n", S[1].name);
	play(f, plans);
	(void)fclose(f);
	if (g_own)
		(void)strlcpy(S[2].name, "OMCI through the platform's own channel", sizeof S[2].name);
	else
		facts();
	log_take();
	if (stay) {
		static struct pollfd q[2];
		int in = 0;
		char key;
		printf("\nomcid goes on in %s/last. Enter ends it\n", below);
		do {
			q[0] = (struct pollfd){ in, POLLIN, 0 };
			q[1] = (struct pollfd){ g_log, POLLIN, 0 };
			(void)poll(q, 2, 1000);
			log_take();
			if (q[0].revents && read(in, &key, 1) <= 0)
				in = -1;                /* nobody is there to press Enter: whoever ends the kit ends omcid */
		} while (omcid_runs() && (in < 0 || !q[0].revents));
	}
	if (g_omcid) {
		(void)kill(g_omcid, SIGTERM);
		for (u32 k = 0; k < 100 && omcid_runs(); k++)
			mono_sleep_ms(20);
		if (omcid_runs())
			(void)kill(g_omcid, SIGKILL);
		log_take();
	}
	printf("\n");
	for (u32 k = 1; k < (g_own ? 3 : STAGES); k++) {
		static const char *const names[STAGES] = { [3] = "the line, the sign-in, the light", [5] = "counters" };
		const struct stage *s = &S[k];
		printf("stage %u  %-40s %s", k, s->name[0] ? s->name : names[k] ? names[k] : "",
		       s->bad ? "DIFFERS" : s->cannot && !s->good ? "not yet" : s->cannot ? "partly" : s->good ? "yes" : "not looked at");
		if (s->good || s->bad)
			printf("  (%u of %u as expected)", s->good, s->good + s->bad);
		printf("%s%s\n", s->note[0] ? "\n         " : "", s->note);
		faults += s->bad != 0;
	}
	return faults ? 1 : 0;
}
