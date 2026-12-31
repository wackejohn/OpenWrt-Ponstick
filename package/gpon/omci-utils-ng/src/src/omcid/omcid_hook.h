/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_HOOK_H
#define OMCID_HOOK_H

#include "base/base.h"
#include "omci_wire.h"
#include "omcid_plat.h"   /* enum plat_cycle */

void omio_init(void);
/* the pure half's start (omcid_hook.c): the OMCI counters count this process (attaches 1) */
void omio_hook_init(void);
/* the start-time PON-line cycle of OUR omcid (omcid_sys_crash.c omio_start_cycle): called by omcid's main after its
 * options, before it opens a device. *crashed = a crash marker was consumed. The result: */
enum { OMIO_START_FIRST = 0,         /* the boot's first omcid (no status document, no crash): nothing done */
       OMIO_START_MARKER_STUCK = 8 };/* a crash marker that cannot be consumed: the line left alone (logged). Else: enum plat_cycle */
int omio_start_cycle(bool *crashed);

bool omio_inproc_tap_on(void);
void omio_inproc_tap(u32 dir, const u8 *m, u32 len, u32 flags, s32 n);
void omio_inproc_record_held(const u8 *msg, u32 len);
struct omio_stats;
const struct omio_stats *omio_counters(void);
void omio_counters_clock(u64 now_ms);
void omio_counters_restore(const struct omio_stats *prev);
/* the rule omio_counters_restore applies, on any two structs (hook_test pins it): *c += *p as described above */
void omio_counters_add(struct omio_stats *c, const struct omio_stats *p);

u32 omio_record(u32 dir, u32 flags, const u8 *m, u32 len);
void omcid_api_omci_count(u32 dir, const u8 *m, u32 len);
void omcid_api_omci_send_failed(void);


#endif
