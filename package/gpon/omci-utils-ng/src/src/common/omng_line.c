/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_line.c — leaving the PON line, and the word to the OLT before a restart; the rules: omng_line.h. */
#include "base/base.h"
#include <string.h>
#include "omng_line.h"

int omng_line_leave(const struct omng_line_ops *ops, struct omng_line_res *r)
{
	u32 off = 0, le = 1;
	memset(r, 0, sizeof *r);
	if (!ops || !ops->ioctl) { r->rc = -22; return r->rc; }
	int e = ops->ioctl(ops->user, OMNG_LINE_FIO_LINE_ENABLE_SET, &off, sizeof off);
	if (e != 0) { r->rc = e < 0 ? e : -5; return r->rc; }
	r->line_asked = true;
	e = ops->ioctl(ops->user, OMNG_LINE_FIO_LINE_ENABLE_GET, &le, sizeof le);
	if (e != 0) { r->rc = e < 0 ? e : -5; return r->rc; }
	r->line_off = le != 1;                             /* omci_api_start's own test: on == 1 */
	if (!r->line_off) r->rc = -5;                      /* line-mutant:readback */
	return r->rc;
}

bool omng_line_upgrade_near(const char *txt, long len, u32 uptime_s)
{
	u32 t = 0;
	long i = 0;
	for (; i < len && i < 9 && txt[i] >= '0' && txt[i] <= '9'; i++) t = t * 10u + (u32)(txt[i] - '0');
	return i > 0 && i + 1 == len && txt[i] == '\n' && t <= uptime_s && uptime_s - t <= OMNG_LINE_UPGRADE_NOTE_S;
}
