/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_sys_text.c — what this directory asks the driver by its text command lines: the line off and on again after a crash, the reason of
 * the last restart, the received light in the driver's own numbers. */
#include "plat/falcon/falcon.h"
#include "../common/omng_line.h"   /* the one leave of the line */
#include "../common/omng_paths.h"
#include "gpon/gpon.h"
#include "slog/slog.h"
#include "str/str.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#if defined(NG_SYS)

const char *falcon_text(int fd, bool optic, const char *cmd)
{
	static char buf[GPON_CLI_BUF];
	return gpon_cli(fd, optic ? GPON_OPTIC : GPON_ONU, cmd, buf, sizeof buf) > 0 ? buf : NULL;
}

/* ---------------------------------------------------------------- the line off and on again, before omcid opens the chip */
#define LINE_GAP_MS 200

/* "errorcode=0" and nothing else that starts with it */
static bool said_ok(const char *r) { return r && str_startswith(r, "errorcode=0") && !(r[11] >= '0' && r[11] <= '9'); }

/* 1 on, 0 off, -1 not known */
static int line_state(int fd)
{
	const char *r = falcon_text(fd, false, "onuleg "), *e;
	if (!said_ok(r) || !(e = strstr(r, "enable=")) || e[7] < '0' || e[7] > '9')
		return -1;
	return e[7] != '0';
}

static int leave_ioctl(void *user, u32 req, void *data, u32 len)
{
	struct gpon_exchange x = { 0, len, data };
	if (ioctl(*(int *)user, (int)req, &x) < 0)
		return -errno;
	return x.error;
}

enum plat_cycle plat_line_cycle(void)
{
	struct timespec gap = { 0, LINE_GAP_MS * 1000 * 1000 };
	enum plat_cycle rc;
	int st, fd = open(GPON_ONU_DEV, O_RDWR | O_CLOEXEC, 0);
	if (fd < 0)
		return PLAT_CYCLE_NO_CHIP;
	st = line_state(fd);
	if (st != 1) {
		rc = st == 0 ? PLAT_CYCLE_WAS_OFF : PLAT_CYCLE_UNREADABLE;
	} else {
		const struct omng_line_ops lo = { leave_ioctl, &fd };
		struct omng_line_res lr;
		bool down, up;
		(void)omng_line_leave(&lo, &lr);
		down = lr.line_asked && lr.line_off;
		if (down)
			nanosleep(&gap, NULL);
		up = said_ok(falcon_text(fd, false, "onules 1"));
		if (!up || line_state(fd) != 1) {         /* never leave the ONU off the PON */
			nanosleep(&gap, NULL);
			up = said_ok(falcon_text(fd, false, "onules 1")) && line_state(fd) == 1;
		}
		rc = !up ? PLAT_CYCLE_LEFT_OFF : !down ? PLAT_CYCLE_STAYED_ON : PLAT_CYCLE_DONE;
	}
	close(fd);
	return rc;
}

/* the driver says goodbye right before the reset (its module parameter dying_gasp): handed over when it changed since the last call; a
 * driver without the parameter: nothing */
void plat_last_gasp_set(bool announce)
{
	static s8 told = -1;
	int fd, r;
	if (told == (s8)announce)
		return;
	fd = open(OMNG_GOODBYE_PARAM, O_WRONLY | O_CLOEXEC);     /* never O_CREAT */
	r = fd < 0 || write(fd, announce ? "on" : "off", announce ? 2 : 3) < 0 ? -errno : 0;
	if (fd >= 0)
		close(fd);
	if (r == 0)
		told = (s8)announce;
	else if (r != -ENOENT)
		slog(LOG_DAEMON | LOG_ERR, "the driver did not take whether a restart is announced to the OLT (%d)", r);
}

/* ---------------------------------------------------------------- the last restart */
enum plat_why plat_restart_reason(struct plat *p)
{
	u32 v = 0;
	if (!p || !falcon_text_reg(falcon_text(p->onu_fd, false, "onurg 32 0x1f20000c "), &v))
		return PLAT_WHY_UNKNOWN;
	return v == 1 ? PLAT_WHY_POWER : v == 3 ? PLAT_WHY_WATCHDOG : v == 4 ? PLAT_WHY_ASKED : PLAT_WHY_UNKNOWN;
}

/* ---------------------------------------------------------------- the received light, for the log */
void plat_light_words(struct plat *p, char *out, u32 cap)
{
	char pw[12], v[12], lo[12], hi[12];
	const char *r;
	falcon_text_pick(falcon_text(p->optic_fd, true, "mm1490opg"), " power_val=", pw);
	falcon_text_pick(falcon_text(p->optic_fd, true, "mm1490ovg"), " voltage_fine_val=", v);
	r = falcon_text(p->optic_fd, true, "bosarcg");
	falcon_text_pick(r, " power_threshold_low=", lo);
	falcon_text_pick(r, " power_threshold_high=", hi);
	snprintf(out, cap, "power_val=%s voltage_fine_val=%s power_threshold_low=%s power_threshold_high=%s", pw, v, lo, hi);
}

#endif /* NG_SYS */
