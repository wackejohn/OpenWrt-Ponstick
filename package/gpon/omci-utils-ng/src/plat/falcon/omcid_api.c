/* SPDX-License-Identifier: GPL-2.0-only */
#include "plat/falcon/falcon.h"
#include "base/base.h"
#include "gpon/gpon.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include "mono/mono.h"
#include "io/io.h"
#include "slog/slog.h"
#include <syslog.h>

#if defined(NG_SYS)

#define OMCID_RX_XLEN 1992u
#define OMCID_RX_BUF  2048u          /* the driver copies the whole element regardless of length (gpon/gpon.h) */


/* one request. Result: the smaller of the ioctl's (0 / -errno) and the driver's error */
int dev_ctl(int fd, u32 cmd, void *p_data, u32 data_sz)
{
	struct gpon_exchange x;
	int rc;
	if (fd < 0)
		return -EBADF;
	if ((cmd >> 29) == 2u && p_data && data_sz)
		memset(p_data, 0, data_sz);
	x.error = 0;
	x.length = data_sz;
	x.p_data = p_data;
	rc = ioctl(fd, (int)cmd, &x);
	if (rc < 0)
		rc = -errno;
	return x.error < rc ? x.error : rc;
}

/* the seams the PURE omci_api_* layer routes through */
static int dev_issue_onu(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	return dev_ctl(ctx->plat->onu_fd, cmd, data, size);
}

static int dev_issue_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	return dev_ctl(ctx->plat->optic_fd, cmd, data, size);
}

static int dev_issue_fd(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	struct plat *p = ctx->plat;
	int f = fd == OMCID_FD_ONU ? p->onu_fd : fd == OMCID_FD_OPTIC ? p->optic_fd :
		fd == OMCID_FD_ONU_EV ? p->onu_fd_nfc : p->optic_fd_nfc;
	return dev_ctl(f, cmd, data, size);
}

int plat_open(struct plat **out, struct omci_ctx *ctx)
{
	static struct plat g_plat;
	struct plat *p = &g_plat;
	memset(p, 0, sizeof *p);
	p->ctx = ctx;
	p->sfp_fd[0] = p->sfp_fd[1] = -1;
	p->exc_fd = -1;
	p->exc_open = falcon_exc_open;
	p->dev_issue = dev_issue_onu;
	p->dev_issue_optic = dev_issue_optic;
	p->dev_issue_fd = dev_issue_fd;
	p->before_line = falcon_light_wait;
	p->now_ms = mono_ms;
	const struct { int *fd; const char *dev; int flags; } f[] = {
		{ &p->onu_fd, OMCID_DEV_ONU, 0 }, { &p->optic_fd, OMCID_DEV_OPTIC, 0 },
		{ &p->onu_fd_nfc, OMCID_DEV_ONU, O_NONBLOCK }, { &p->optic_fd_nfc, OMCID_DEV_OPTIC, O_NONBLOCK } };
	bool all = true;
	for (u32 i = 0; i < ARRAY_LEN(f); i++) {
		*f[i].fd = open(f[i].dev, O_RDWR | O_CLOEXEC | f[i].flags);
		if (*f[i].fd < 0) {
			slog(LOG_DAEMON | LOG_ERR, "[omcid] %s does not open (%d)", f[i].dev, errno);
			all = false;
		}
	}
	if (!all) {
		plat_close(p);
		return PLAT_FAILED;
	}
	*out = p;
	return 0;
}

void plat_close(struct plat *p)
{
	int *f[] = { &p->onu_fd, &p->onu_fd_nfc, &p->optic_fd, &p->optic_fd_nfc, &p->sfp_fd[0], &p->sfp_fd[1], &p->exc_fd };
	for (u32 i = 0; i < ARRAY_LEN(f); i++) {
		if (*f[i] >= 0)
			close(*f[i]);
		*f[i] = -1;
	}
}

static int sfp_ioctl(void *user, u32 page, u32 cmd, void *payload, u32 size)
{
	struct plat *p = user;
	struct gpon_exchange x = { 0, size, payload };
	char path[24];
	if (!p || page >= ARRAY_LEN(p->sfp_fd))
		return -1;
	if (p->sfp_fd[page] < 0) {
		snprintf(path, sizeof path, "/dev/sfp_eeprom%u", page);
		p->sfp_fd[page] = open(path, O_RDWR | O_CLOEXEC);
		if (p->sfp_fd[page] < 0)
			return -1;
	}
	return ioctl(p->sfp_fd[page], (int)cmd, &x) != 0 ? -1 : x.error;
}

int plat_eeprom_get(struct plat *p, u32 page, u16 at, u8 *buf, u16 len)
{
	return falcon_said(falcon_eeprom_get(sfp_ioctl, p, page, at, buf, len));
}

u32 plat_fds(const struct plat *p, int fds[PLAT_FDS_MAX])
{
	fds[0] = p->onu_fd_nfc;
	fds[1] = p->optic_fd_nfc;
	fds[2] = p->exc_fd;
	return p->exc_fd < 0 ? 2 : 3;
}

#define DL_WINDOW_PROC "/proc/driver/onu/gpe_omci_dl_data"
long plat_sections_read(struct plat *p, u8 *window, u32 cap)
{
	int fd = open(DL_WINDOW_PROC, O_RDONLY | O_CLOEXEC, 0);
	long n;
	(void)p;
	if (fd < 0)
		return PLAT_FAILED;
	n = io_read_full(fd, window, cap);        /* a seq file: records of <= 0x200 bytes until EOF */
	(void)close(fd);
	return n < 0 ? PLAT_FAILED : n;
}

static int onu_event(struct plat *p, struct plat_event *e)
{
	static u8 elem[OMCID_RX_BUF];
	struct gpon_exchange x = { 0, OMCID_RX_XLEN, elem };
	u32 id, len;
	memset(elem, 0, OMCID_RX_XLEN);          /* a pure-READ request: dev_ctl's memset */
	if (ioctl(p->onu_fd_nfc, OMCID_IOC_EVENT_FIFO, &x) < 0)
		return errno == EAGAIN ? 0 : PLAT_FAILED;
	if (x.error < 0 || x.length == 0)
		return 0;
	id = get_be32(elem);
	if (id != OMCID_EV_OMCI) {
		len = get_be32(elem + 4);
		if (8u + len > OMCID_RX_BUF)
			return PLAT_FAILED;
		falcon_onu_event(p, id, elem + 8, len, e);
		return 1;
	}
	len = get_be32(elem + 8);
	if (len < 4u || 12u + len - 4u > OMCID_RX_BUF)
		return 0;
	e->ev = PLAT_EV_OMCI;
	e->u.omci.msg = elem + 12;
	e->u.omci.len = len - 4u;
	return 1;
}

static int optic_event(struct plat *p, struct plat_event *e)
{
	u8 el[16];
	u32 id, len;
	int rc;
	if (p->optic_popped) {      /* one element a pass: the poll says whether there are more */
		p->optic_popped = false;
		return 0;
	}
	memset(el, 0, sizeof el);
	rc = dev_ctl(p->optic_fd_nfc, OMCID_IOC_OPTIC_EVENT_FIFO, el, sizeof el);
	if (rc < 0)
		return rc == -EAGAIN ? 0 : PLAT_FAILED;
	id = get_be32(el);
	if (!id)
		return 0;
	len = get_be32(el + 4);
	falcon_optic_event(p, id, el + 8, len < 8u ? len : 8u, e);
	p->optic_popped = true;
	return 1;
}

int plat_event(struct plat *p, int fd, struct plat_event *e)
{
	return fd < 0 ? falcon_held_event(e) : fd == p->optic_fd_nfc ? optic_event(p, e) : fd == p->exc_fd ? falcon_exc_event(p, e) : onu_event(p, e);
}

#endif /* NG_SYS */
