/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_modmib.h — THE MODULE'S OWN MIB: what the module shows an OLT where neither a model nor a file of the owner's says otherwise. It is made from
 * the platform's numbers (struct plat_caps), as the text of a MIB template: the loader reads it as it reads an owner's file, so the settings
 * and a model's rows lie over both in the same way. */
#ifndef OMCID_MODMIB_H
#define OMCID_MODMIB_H

#include "base/base.h"

struct plat_caps;

/* where omcid leaves the text it made, for whoever wants to compare the MIB with it (GPON > MIB, omng mib); as a template's path (-p) each
 * of the two names stands for the text itself, which is made anew at every MIB build and never read from there */
#define OMCID_MODMIB_DIR  "/var/run/omci-ng/"
#define OMCID_MODMIB_PPTP_INI "module_pptp.ini"
#define OMCID_MODMIB_VEIP_INI "module_veip.ini"

enum omcid_modmib { OMCID_MODMIB_FILE = -1 /* a file */, OMCID_MODMIB_PPTP, OMCID_MODMIB_VEIP };
enum omcid_modmib omcid_modmib_of(const char *path);
/* the text into out: its length, 0 = it does not fit, or the platform's numbers are none it can show (omcid_plat.h, struct plat_caps) */
u32 omcid_modmib_text(const struct plat_caps *c, enum omcid_modmib which, char *out, u32 cap);

#endif
