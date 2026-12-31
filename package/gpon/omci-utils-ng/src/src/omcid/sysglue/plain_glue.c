/* SPDX-License-Identifier: GPL-2.0-only */
/* plain_glue.c — omcid_glue.h without OpenWrt: the settings are read from the files /etc/config/<package> with our own reader of their
 * format (lib/ucf), and the command line answers on a datagram socket. Linked in the place of uci_glue.c and ubus_glue.c.
 *
 * PLAIN_SOCK takes one line of omcid's command line a datagram (`help` lists them) from a socket that has a name of its own. The answer is
 * the JSON object the ubus method `cli` answers with (src/common/omci_cli.h), in as many datagrams as it needs: a newline ends it, and there
 * is none in it. The line "more T" asks for the next page of a long one. Nobody configures network interfaces here: what the OLT
 * asks of them is taken and not carried out. */
#include "omcid_glue.h"
#include "omcid_rbjson.h"
#include "../../common/omci_cli.h"
#include "io/io.h"
#include "mono/mono.h"
#include "ucf/ucf.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define PLAIN_SOCK "/var/run/omcid_cli.sock"
#define PLAIN_PART 32768u                    /* a datagram: what a socket holds by default takes several */

/* ================================================================================= the settings */
long omcid_glue_uci_get(const char *path, char *out, uint32_t cap)
{
	static char v[65536];
	if (!cap)
		return -1;
	out[0] = 0;
	if (ucf_get_str(path, v, sizeof v) != 0)
		return -1;
	return (long)strlcpy(out, v, cap);
}

/* each read reads the file anew */
void omcid_glue_uci_batch_begin(void) { }
void omcid_glue_uci_batch_end(void) { }

int omcid_glue_uci_pkg_err(const char *pkg, char *why, uint32_t cap)
{
	struct ucf_big b = { 0 };
	struct arena a;
	ucf_pkg p = { .err = NULL };
	int rc = ucf_load_grow(&p, &a, pkg, NULL, &b), r = 0;
	if (cap)
		why[0] = 0;
	if (rc == -ENOENT) {
		snprintf(why, cap, "the file is missing");
		r = 1;
	} else if (rc != 0) {
		snprintf(why, cap, "%s at line %d", p.err ? p.err : "it cannot be read", p.err_line);
		r = -1;
	} else if (!strcmp(pkg, "gpon") && !ucf_find_sec(&p, "onu")) {
		snprintf(why, cap, "it has no section 'onu'");
		r = 2;
	}
	ucf_big_free(&b);
	return r;
}

int omcid_glue_uci_pkg_ok(const char *pkg)
{
	char why[128];
	return omcid_glue_uci_pkg_err(pkg, why, sizeof why) == 0 ? 0 : -1;
}

/* ================================================================================= the command line */
static struct {
	int fd;                              /* -1: not open */
	struct sockaddr_un who; socklen_t who_len;
	char line[4096];
	bool waits;                          /* a line omcid has not taken yet */
	char out[2u * OMCI_CLI_PAGE + 256u];  /* a page, with its newlines and quotes written as two characters */
	strbuf sb;
	struct omcid_rbjson j;
} C = { .fd = -1 };

void omcid_glue_ubus_setup(omcid_glue_event_fn ev, void *user, omcid_glue_log_fn log) { (void)ev; (void)user; (void)log; }

int omcid_glue_ubus_connect(void)
{
	C.fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (C.fd < 0)
		return -1;
	(void)unlink(PLAIN_SOCK);
	if (io_unix_bind(C.fd, PLAIN_SOCK) == 0)
		return 0;
	(void)close(C.fd);
	C.fd = -1;
	return -1;
}

int omcid_glue_ubus_fd(void) { return C.waits ? -1 : C.fd; }

int omcid_glue_ubus_service(uint64_t now_ms, int readable)
{
	ssize_t n;
	(void)now_ms;
	if (!readable || C.waits)
		return 0;
	C.who_len = sizeof C.who;
	n = recvfrom(C.fd, C.line, sizeof C.line - 1u, 0, (struct sockaddr *)&C.who, &C.who_len);
	if (n <= 0)
		return 0;
	C.line[n] = 0;
	C.line[strcspn(C.line, "\n")] = 0;
	C.waits = true;
	return 0;
}

uint64_t omcid_glue_ubus_next_due(void) { return 0; }
int omcid_glue_ubus_object(void) { return 0; }
void omcid_glue_api_setup(omcid_glue_api_inline_fn fn) { (void)fn; }
int omcid_glue_api_pending(void) { return C.waits; }

int omcid_glue_api_take(struct omcid_api_req *r)
{
	if (!C.waits)
		return 0;
	C.waits = false;
	memset(r, 0, sizeof *r);
	r->kind = OMCID_API_CLI;
	if (!strncmp(C.line, "more ", 5)) {
		r->have = OMCID_AH_MORE;
		r->more = (uint32_t)strtoul(C.line + 5, NULL, 10);
		return 1;
	}
	r->have = OMCID_AH_LINE;
	r->ptext = C.line;
	r->ptext_len = (uint32_t)strlen(C.line);
	return 1;
}

const struct omcid_rb_ops *omcid_glue_api_reply_begin(void)
{
	sb_init(&C.sb, C.out, sizeof C.out);
	sb_putc(&C.sb, '{');
	return omcid_rbjson_init(&C.j, &C.sb, false);
}

void omcid_glue_api_send(uint32_t slot)
{
	const uint64_t until = mono_ms() + 500u;     /* who asks and does not read is not waited for */
	(void)slot;
	sb_puts(&C.sb, "}\n");
	for (uint32_t at = 0; at < C.sb.len; ) {
		const uint32_t n = MIN(C.sb.len - at, PLAIN_PART);
		if (sendto(C.fd, C.out + at, n, 0, (const struct sockaddr *)&C.who, C.who_len) == (ssize_t)n)
			at += n;
		else if ((errno != EAGAIN && errno != EINTR) || mono_ms() >= until)
			return;
		else
			mono_sleep_ms(1);
	}
}

/* ================================================================================= what only OpenWrt has */
int omcid_glue_ubus_take(struct omcid_glue_req *out) { (void)out; return 0; }
void omcid_glue_ubus_reply(uint32_t slot, const struct omcid_glue_reply *r) { (void)slot; (void)r; }
int omcid_glue_net_set(const char *name, const struct omcid_net_opt *o, uint32_t n) { (void)name; (void)o; (void)n; return 0; }
int omcid_glue_net_remove(const char *name) { (void)name; return 0; }

int omcid_glue_net_device(const char *iface, char *out, uint32_t cap, int timeout_ms)
{
	char path[96];
	(void)timeout_ms;
	snprintf(path, sizeof path, "network.%s.device", iface);
	return omcid_glue_uci_get(path, out, cap) > 0 ? 0 : -1;
}

int omcid_glue_ev_subscribed(int obj) { (void)obj; return 0; }
const struct omcid_rb_ops *omcid_glue_ev_begin(int obj) { (void)obj; return 0; }
void omcid_glue_ev_send(int obj, const char *type) { (void)obj; (void)type; }
void omcid_glue_ev_counts(struct omcid_ev_counts out[OMCID_EV_OBJ_N]) { memset(out, 0, OMCID_EV_OBJ_N * sizeof out[0]); }
