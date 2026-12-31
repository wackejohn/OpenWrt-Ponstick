/* SPDX-License-Identifier: GPL-2.0-only */
/* wire.c — a socket in the place of the fibre: linked into build/plat/<name>/omcid_wire, which is omcid on that platform with the OMCI
 * messages of the kit (kit.c) instead of an OLT's. The platform's own code stays as it is: the linker leads omcid's calls of the
 * functions below through this file (--wrap), and each of them calls the platform's own as well.
 *
 * One datagram is one of two things:
 *     'o' and an OMCI message, with its check value or without (from omcid always without)
 *     a line of text: a question or a frame of the kit's, answered by "." or "cannot" behind whatever there was to say
 * What is handed to the platform is written down in WIRE_PLANS, a line for each plan, with the platform's answer.
 */
#include "wire.h"
#include "../plan/plat_plan.h"
#include "io/io.h"
#include "str/str.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define WIRE_SOCK  "/var/run/omcid_line.sock"
#define WIRE_OLT   "/var/run/omcid_olt.sock"
#define WIRE_PLANS "/var/run/omcid_plan.jsonl"

u32  __real_plat_fds(const struct plat *p, int fds[PLAT_FDS_MAX]);
u32  __wrap_plat_fds(const struct plat *p, int fds[PLAT_FDS_MAX]);
int  __real_plat_event(struct plat *p, int fd, struct plat_event *e);
int  __wrap_plat_event(struct plat *p, int fd, struct plat_event *e);
int  __wrap_plat_omci_send(struct plat *p, const u8 *msg, u32 len);
int  __real_plat_frame_want(struct plat *p, u32 kinds, bool on);
int  __wrap_plat_frame_want(struct plat *p, u32 kinds, bool on);
int  __real_plat_frame_pass(struct plat *p);
int  __wrap_plat_frame_pass(struct plat *p);
int  __real_plat_group_set(struct plat *p, const struct plat_group *g);
int  __wrap_plat_group_set(struct plat *p, const struct plat_group *g);
int  __real_plat_group_del(struct plat *p, const struct plat_group *g);
int  __wrap_plat_group_del(struct plat *p, const struct plat_group *g);
int  __real_plat_plan_apply(struct plat *p, const struct plat_plan *now, const struct plat_plan *was, const plat_key *unsure, u32 nunsure,
			    struct plat_outcome *o, u32 *n);
int  __wrap_plat_plan_apply(struct plat *p, const struct plat_plan *now, const struct plat_plan *was, const plat_key *unsure, u32 nunsure,
			    struct plat_outcome *o, u32 *n);

static struct {
	int fd;                     /* the socket's + 1; 0: not open yet */
	bool joins;                 /* the platform takes joins to the CPU */
	bool join;                  /* the last one was the kit's */
	u8 msg[4400], eth[2048];
} W;

static int wire_fd(void)
{
	int fd;
	if (W.fd)
		return W.fd - 1;
	fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	(void)unlink(WIRE_SOCK);
	if (fd < 0 || io_unix_bind(fd, WIRE_SOCK) != 0) {
		fprintf(stderr, "the kit's wire: " WIRE_SOCK " cannot be opened\n");
		_exit(1);
	}
	W.fd = fd + 1;
	return fd;
}

int kit_fibre(void)
{
	const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	(void)unlink("/var/run/omcid_fibre.sock");
	if (fd >= 0 && (io_unix_bind(fd, "/var/run/omcid_fibre.sock") != 0 || io_unix_connect(fd, "/var/run/omcid_fibre_olt.sock") != 0)) {
		(void)close(fd);
		return -1;
	}
	return fd;
}

static int out(u8 kind, const void *b, u32 n)
{
	static struct sockaddr_un olt = { .sun_family = AF_UNIX, .sun_path = WIRE_OLT };
	struct iovec v[2] = { { &kind, 1 }, { (void *)(uintptr_t)b, n } };
	struct msghdr h = { .msg_name = &olt, .msg_namelen = sizeof olt, .msg_iov = v + !kind, .msg_iovlen = 1u + !!kind };
	return sendmsg(wire_fd(), &h, 0) < 0 ? -errno : 0;
}
void wire_say(const char *line) { (void)out(0, line, (u32)strlen(line)); }

/* the platform says that its line is off: then no light passes, either way */
static bool line_off(struct plat *p)
{
	bool on = true;
	return plat_line_get(p, &on) == 0 && !on;
}

/* ================================================================================= the kit's lines */
__attribute__((weak)) int plat_kit_line(struct plat *p, const char *line, struct plat_event *e) { (void)p; (void)line; (void)e; return -1; }

static int hex(const char *t, u8 *b, u32 cap)
{
	u32 n = 0;
	for (; n < cap && hex_digit(t[0]) >= 0 && hex_digit(t[1]) >= 0; t += 2)
		b[n++] = (u8)(hex_digit(t[0]) << 4 | hex_digit(t[1]));
	return *t ? -1 : (int)n;
}

/* "fact NAME ANSWER TEXT": the text says what was read, where the answer is 0 */
static void fact(const char *name, int rc, const char *text)
{
	char t[128];
	snprintf(t, sizeof t, "fact %s %d %s", name, rc, rc ? "" : text);
	wire_say(t);
}

/* what the platform answers when it is asked for everything that can be read without harm. An identity is not told, only that there is one */
static void facts(struct plat *p)
{
	static const char *const light[] = { "light_rx", "light_tx", "light_rx_uw", "light_tx_uw", "voltage", "bias", "temperature" };
	static u64 count[PLAT_PORT_N];
	struct plat_signin s = { 0 };
	struct plat_ranging r = { 0 };
	struct plat_image img[2] = { 0 };
	struct plat_id id;
	bool on = false;
	char t[80] = "";
	u8 type = 0;
	int rc;
	rc = plat_line_get(p, &on);
	fact("line", rc, on ? "on" : "off");
	rc = plat_signin_get(p, &s);
	snprintf(t, sizeof t, "O%u", s.state);
	fact("sign-in", rc, t);
	fact("identity", plat_id_get(p, PLAT_ID_SERIAL | PLAT_ID_PASSWORD, &id), "there is one");
	explicit_bzero(&id, sizeof id);
	rc = plat_ranging_get(p, &r);
	snprintf(t, sizeof t, "ONU-ID %u, %u ns", r.onu_id, r.response_ns);
	fact("ranging", rc, t);
	for (u32 i = 0; i < ARRAY_LEN(light); i++) {
		u16 v = 0x8000;
		rc = plat_light_get(p, (enum plat_light)i, &v);
		snprintf(t, sizeof t, v == 0x8000 ? "none" : i <= PLAT_L_TX_UW || i == PLAT_L_TEMP ? "%d" : "%u", i <= PLAT_L_TX_UW || i == PLAT_L_TEMP ? (s16)v : v);
		fact(light[i], rc, t);
	}
	rc = plat_port_works(p, 0, &on);
	fact("port", rc, on ? "up" : "down");
	rc = plat_port_type(p, 0, &type);
	snprintf(t, sizeof t, "%u", type);
	fact("port_type", rc, t);
	rc = plat_count_get(p, PLAT_CT_PORT, 0, PLAT_SPAN_TOTAL, count);
	snprintf(t, sizeof t, "%llu frames in, %llu out", (unsigned long long)count[PLAT_PORT_RX_FRAMES], (unsigned long long)count[PLAT_PORT_TX_FRAMES]);
	fact("port_count", rc, t);
	rc = plat_count_get(p, PLAT_CT_GEM, 1000, PLAT_SPAN_TOTAL, count);      /* (line.txt's internet) */
	snprintf(t, sizeof t, "%llu frames in, %llu out", (unsigned long long)count[PLAT_GEM_RX_FRAMES], (unsigned long long)count[PLAT_GEM_TX_FRAMES]);
	fact("gem_count", rc, t);
	rc = plat_count_get(p, PLAT_CT_PORT, 0, PLAT_SPAN_NOW, count);
	fact("port_quarter", rc, "kept by the chip");
	rc = plat_images(p, img);
	snprintf(t, sizeof t, "image %u runs", img[1].running);
	fact("images", rc, t);
}

/* "join VLAN HEX": a join of the router's, as the platform hands one over: behind the rules towards the OLT; VLAN: what the router gave it,
 * 4096 none */
static int join(const char *line, struct plat_event *e)
{
	struct plat_frame *f = &e->u.frame;
	const char *h = strchr(line + 5, ' ');
	unsigned vid = 0;
	int n;
	if (!W.joins || !h || sscanf(line + 5, "%u", &vid) != 1 || (n = hex(h + 1, W.eth, sizeof W.eth)) < 14)
		return -1;
	*f = (struct plat_frame){ .why = PLAT_FR_JOIN, .from_router = true, .vid = (u16)vid, .eth = W.eth, .len = (u32)n };
	while (f->tags < 3 && 16u + 4u * f->tags < f->len && (get_be16(W.eth + 12 + 4 * f->tags) == 0x8100 || get_be16(W.eth + 12 + 4 * f->tags) == 0x88a8))
		f->tags++;
	W.join = true;
	e->ev = PLAT_EV_FRAME;
	return 0;
}

/* ================================================================================= omcid's calls */
u32 __wrap_plat_fds(const struct plat *p, int fds[PLAT_FDS_MAX])
{
	int own[PLAT_FDS_MAX];
	const u32 n = __real_plat_fds(p, own);
	fds[0] = wire_fd();                             /* the first one carries the OMCI messages. (A platform's fourth finds no room) */
	for (u32 i = 0; i < n && i + 1 < PLAT_FDS_MAX; i++)
		fds[i + 1] = own[i];
	return MIN(n + 1u, PLAT_FDS_MAX);
}

int __wrap_plat_event(struct plat *p, int fd, struct plat_event *e)
{
	ssize_t n;
	if (fd < 0 || fd != wire_fd()) {
		const int rc = __real_plat_event(p, fd, e);
		if (rc > 0 && e->ev == PLAT_EV_OMCI)
			e->ev = PLAT_EV_NONE;           /* a real OLT is not listened to */
		return rc;
	}
	e->ev = PLAT_EV_NONE;
	n = recv(fd, W.msg, sizeof W.msg - 1u, 0);
	if (n < 0)
		return errno == EAGAIN || errno == EINTR ? 0 : -errno;
	W.msg[n] = 0;
	if (n > 0 && W.msg[0] == 'o') {
		if (line_off(p))
			return 1;
		e->ev = PLAT_EV_OMCI;
		e->u.omci.msg = W.msg + 1;
		e->u.omci.len = (u32)n - 1u;
		return 1;
	}
	if (str_eq((char *)W.msg, "facts"))
		facts(p);
	else if ((str_startswith((char *)W.msg, "join ") ? join((char *)W.msg, e) : plat_kit_line(p, (char *)W.msg, e)) != 0) {
		wire_say("cannot");
		return 1;
	}
	wire_say(".");
	return 1;
}

int __wrap_plat_omci_send(struct plat *p, const u8 *msg, u32 len) { return line_off(p) ? -ENOTCONN : out('o', msg, len); }

int __wrap_plat_frame_want(struct plat *p, u32 kinds, bool on)
{
	const int rc = __real_plat_frame_want(p, kinds, on);
	if (kinds & 1u << PLAT_FR_JOIN)
		W.joins = on && rc == 0;
	return rc;
}

int __wrap_plat_frame_pass(struct plat *p)
{
	if (!W.join)
		return __real_plat_frame_pass(p);
	W.join = false;
	wire_say("pass");
	return 0;
}

static int group(const char *what, const struct plat_group *g, int rc)
{
	char t[128];
	strbuf s;
	sb_init(&s, t, sizeof t);
	sb_printf(&s, "group %s ", what);
	sb_puthex(&s, g->addr, g->v6 ? 16 : 4);
	sb_printf(&s, " vlan %u %s %u", g->vid, g->exclude ? "all but" : "only", g->nsrc);
	if (rc)
		sb_printf(&s, " failed %d", rc);
	wire_say(t);
	return rc;
}
int __wrap_plat_group_set(struct plat *p, const struct plat_group *g) { return group("set", g, __real_plat_group_set(p, g)); }
int __wrap_plat_group_del(struct plat *p, const struct plat_group *g) { return group("gone", g, __real_plat_group_del(p, g)); }

int __wrap_plat_plan_apply(struct plat *p, const struct plat_plan *now, const struct plat_plan *was, const plat_key *unsure, u32 nunsure,
			   struct plat_outcome *o, u32 *n)
{
	static const char *const states[] = { "in force", "refused", "not known" };
	static char t[1u << 20], doc[1u << 19];
	static bool any;
	struct plat_plan copy = *now;
	const int rc = __real_plat_plan_apply(p, now, was, unsure, nunsure, o, n);
	const int fd = open(WIRE_PLANS, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | (any ? 0 : O_TRUNC), 0644);
	u32 many[3] = { 0 };
	char k[PLAN_KEY_TEXT];
	strbuf s;
	sb_init(&s, t, sizeof t);
	any = true;
	copy.number = 0;                                /* (two texts are equal when the plans are) */
	sb_printf(&s, "{\"number\":%u,\"rc\":%d,\"odd\":[", now->number, rc);
	for (u32 i = 0; rc == 0 && i < *n; i++) {
		many[MIN(o[i].state, 2u)]++;
		if (o[i].state == PLAT_IN_FORCE && !o[i].text[0])
			continue;
		sb_printf(&s, "%s\"%s %s%s", s.buf[s.len - 1] == '[' ? "" : ",", plan_key_text(o[i].key, k), states[MIN(o[i].state, 2u)], o[i].text[0] ? ": " : "");
		for (const char *c = o[i].text; *c && c < o[i].text + sizeof o[i].text; c++)
			sb_putc(&s, *c < ' ' || *c == '"' || *c == '\\' ? '\'' : *c);
		sb_putc(&s, '"');
	}
	sb_printf(&s, "],\"in_force\":%u,\"refused\":%u,\"not_known\":%u,\"doc\":", many[0], many[1], many[2]);
	sb_puts(&s, plan_write(&copy, doc, sizeof doc) < 0 ? "null" : doc);
	sb_puts(&s, "}\n");
	if (fd >= 0) {
		(void)io_write_all(fd, s.buf, s.len);
		(void)close(fd);
	}
	return rc;
}
