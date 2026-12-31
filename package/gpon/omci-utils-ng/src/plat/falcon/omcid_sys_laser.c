/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_sys_laser.c — omcid_laser.h on the module: the calibration's stamp, mod_onu's pon_line, mod_optic's state and events.
 * The events are read on a handle of its own (the driver keeps a FIFO per open file): the daemon's handle keeps every event for its
 * loop. */
#include "plat/falcon/falcon.h"
#include "omcid_laser.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#define CAL_STAMP "/etc/optic/.goi_recovered"                    /* config_onu boot, step R: written when it was read */
#define LINE_PARAM "/sys/module/mod_onu/parameters/pon_line"     /* "off": enabling the line leaves it down */
#define IOC_GOI_EXT_STATUS_GET 0x405cc90fu
#define EXT_STATUS_SIZE 92u
#define EXT_STATUS_STATE 3u
#define EV_STATE_CHANGE 1u

struct lw { struct plat *p; int fd; };

static bool lw_calibrated(void *u)
{
	(void)u;
	return access(CAL_STAMP, F_OK) == 0;
}

int plat_line_held(void)
{
	char v[16];
	long n = io_read_file(LINE_PARAM, v, sizeof v);
	return n <= 0 ? PLAT_CANNOT : str_startswith(v, "off");
}

static bool lw_line_off(void *u) { (void)u; return plat_line_held() == 1; }

static int lw_state(void *u)
{
	struct lw *w = u;
	u8 st[EXT_STATUS_SIZE];
	if (dev_ctl(w->p->optic_fd, IOC_GOI_EXT_STATUS_GET, st, sizeof st) < 0)
		return -1;
	return st[EXT_STATUS_STATE];
}

static int lw_listen(void *u)
{
	struct lw *w = u;
	u32 one = 1;
	w->fd = open(OMCID_DEV_OPTIC, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (w->fd < 0)
		return -1;
	if (dev_ctl(w->fd, OMCID_IOC_OPTIC_EVENT_SET, &one, sizeof one) == 0)
		return 0;
	close(w->fd);
	return -1;
}

static int lw_next_state(void *u, u32 ms)
{
	struct lw *w = u;
	struct pollfd pf = { w->fd, POLLIN, 0 };
	int r = poll(&pf, 1, (int)ms);
	if (r == 0 || (r < 0 && errno == EINTR))
		return -1;
	if (r < 0 || !(pf.revents & POLLIN))
		return -2;
	for (bool any = false;; any = true) {
		u8 el[16];
		if (dev_ctl(w->fd, OMCID_IOC_OPTIC_EVENT_FIFO, el, sizeof el) < 0)
			return any ? -1 : -2;            /* read empty (a readable FIFO that gives nothing: do not turn on it) */
		if (get_be32(el) == EV_STATE_CHANGE)
			return (int)(get_be32(el + 8) & 0xffu);
	}
}

static void lw_unlisten(void *u)
{
	struct lw *w = u;
	close(w->fd);
}

void falcon_light_wait(struct plat *p, struct plat_started *s)
{
	static const struct omcid_laser_ops ops = { lw_calibrated, lw_line_off, lw_state, lw_listen, lw_next_state, lw_unlisten,
						    mono_ms };
	struct lw w = { p, -1 };
	s->from_ms = mono_ms();
	s->late_s = omcid_laser_wait(&ops, &w, OMCID_LASER_BOUND_MS) == OMCID_LASER_LATE ? OMCID_LASER_BOUND_MS / 1000u : 0u;
	s->light_ms = mono_ms();
	(void)plat_tick(p, s->light_ms);   /* the laser's slope may be known by now; else omcid's loop asks again */
}
