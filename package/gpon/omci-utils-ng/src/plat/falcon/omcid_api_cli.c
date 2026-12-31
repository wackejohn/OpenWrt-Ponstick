/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_api_cli.c — the driver request only the command line makes (omcid_cli.c vig). */
#include "plat/falcon/falcon.h"
#include "base/base.h"
#include <string.h>

int plat_version_get(struct plat *p, char *out, u32 cap)
{
	static u8 buf[480];
	u32 n;
	memset(buf, 0, sizeof buf);
	if (omci_api_issue(p ? p->ctx : NULL, OMCID_IOC_ONU_VERSION_GET, buf, sizeof buf) != 0)
		return PLAT_FAILED;
	n = (u32)strnlen((const char *)buf, sizeof buf);
	if (n >= cap)
		return PLAT_FAILED;
	memcpy(out, buf, n);
	out[n] = 0;
	return 0;
}
