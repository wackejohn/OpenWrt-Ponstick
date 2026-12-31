/* SPDX-License-Identifier: GPL-2.0-only */
/* wire.h — the test kit's fibre (wire.c) */
#ifndef PLAT_KIT_WIRE_H
#define PLAT_KIT_WIRE_H

#include "../../src/omcid/omcid_plat.h"

/* Optional, a platform's own: one line of the kit's that the wire does not know itself. Return 0, and fill *e where the line is
 * something omcid has to hear of; -1: not known here. The kit sends two of them:
 *     up HEX              an Ethernet frame enters at the router's port
 *     down GEMPORT HEX    one arrives in that GEM port
 * and wants for each frame that leaves the module, before the return, a wire_say() of
 *     out router QUEUE HEX   ·   out gem GEMPORT PRIORITY QUEUE HEX          (QUEUE: a number for a reader, or -) */
int plat_kit_line(struct plat *p, const char *line, struct plat_event *e);

/* THE FIBRE ON A PC, for a platform's own OMCI channel: a descriptor to use where the driver's would be. Not blocking; a read() is one message of
 * the kit's with its check value behind it, a write() one of omcid's, with or without. -1: no kit runs. `make kit PLAT=<name> OWN=1` plays the
 * operator's messages through it, and nothing else in that omcid is the kit's */
int kit_fibre(void);

/* one line to whoever plays the OLT */
void wire_say(const char *line);

#endif
