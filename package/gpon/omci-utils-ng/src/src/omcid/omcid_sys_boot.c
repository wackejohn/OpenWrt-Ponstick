/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_onu3g.h"
#include "base/base.h"
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#define PSTORE "/sys/fs/pstore"
#define LOG_MAX (64u * 1024u)

/* the file's first LOG_MAX bytes into a static buffer; its length, 0 = none */
static u32 slurp(const char *path, char **out)
{
	static char buf[LOG_MAX];
	int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW, 0);
	u32 n = 0;
	if (fd < 0)
		return 0;
	while (n < sizeof buf) {
		ssize_t r = read(fd, buf + n, sizeof buf - n);
		if (r <= 0)
			break;
		n += (u32)r;
	}
	close(fd);
	*out = buf;
	return n;
}

bool omcid_sys_boot_facts(struct omci_ctx *ctx, struct omcid_onu3g_boot *b)
{
	u32 n;
	char *t = NULL;
	memset(b, 0, sizeof *b);
	b->chip = ctx ? plat_restart_reason(ctx->plat) : PLAT_WHY_UNKNOWN;
	if ((n = slurp(PSTORE "/console-ramoops-0", &t)) != 0) {
		(void)omcid_boot_parse_who(t, n, b->who, sizeof b->who);
		b->panic = omcid_boot_parse_panic(t, n);
	}
	return true;
}
