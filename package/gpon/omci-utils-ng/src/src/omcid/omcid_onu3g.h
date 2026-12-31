/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_ONU3G_H
#define OMCID_ONU3G_H
#include "omcid.h"

/* U-Boot's reset-cause code (the boot-ROM word 0xBF20000C; the luci.gpon REBOOTCAUSE block reads the same word): 0 = not read */
struct omcid_onu3g_boot {
	enum plat_why chip;   /* the chip's own word */
	bool panic;      /* the previous boot left a panic / oops record (ramoops dmesg) */
	char who[24];    /* the requester of our last reboot: "omci-ng: reboot requested by <who>:" in the previous boot's log ("" = none) */
};

enum { OMCID_ONU3G_UNKNOWN = 0, OMCID_ONU3G_OMCI = 1, OMCID_ONU3G_POWER = 2, OMCID_ONU3G_CRASH = 8, OMCID_ONU3G_APP = 9 };

/* the facts -> Nokia's code (pure) */
u8 omcid_onu3g_code(const struct omcid_onu3g_boot *b);
/* the SYS tier's reader (NULL = none: the reason reads 0); setting it also forgets the cached code (tests) */
void omcid_onu3g_boot_source(bool (*fn)(struct omci_ctx *ctx, struct omcid_onu3g_boot *b));
/* the module re-registered in place of a restart the OLT asked for: the reason reads OMCID_ONU3G_OMCI from the next MIB build on */
void omcid_onu3g_restarted(void);
/* the SYS tier's reader itself (omcid_sys_boot.c) */
bool omcid_sys_boot_facts(struct omci_ctx *ctx, struct omcid_onu3g_boot *b);
/* the pure parsers it uses (tested on the host): the last requester named in a kernel log text; whether a ramoops dmesg text records a
 * panic or an oops */
bool omcid_boot_parse_who(const char *log, u32 len, char *who, u32 cap);
bool omcid_boot_parse_panic(const char *log, u32 len);
#endif
