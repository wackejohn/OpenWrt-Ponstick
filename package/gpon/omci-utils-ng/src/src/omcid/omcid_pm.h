/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_PM_H
#define OMCID_PM_H

#include "omcid.h"
#include "base/base.h"
#include <sys/socket.h>

/* ========================================================================================= the PM class ids (DATA) */
#define PM_CLS_ETH_PMHD      24u
#define PM_CLS_BRIDGE_PMHD   51u
#define PM_CLS_BP_PMHD       52u
#define PM_CLS_ETH_PMHD2     89u
#define PM_CLS_IPHOST_MON   135u
#define PM_CLS_GEM_PMHD     267u
#define PM_CLS_THR1         273u
#define PM_CLS_THR2         274u
#define PM_CLS_GAL_PMHD     276u
#define PM_CLS_ETH_PMHD3    296u
#define PM_CLS_FEC_PMHD     312u
#define PM_CLS_EFR_DS       321u
#define PM_CLS_EFR_US       322u
#define PM_CLS_EXT_PMHD     334u
#define PM_CLS_CTP_PMHD     341u
#define PM_CLS_ENERGY_PMHD  343u
#define PM_CLS_EXT_PMHD64   425u

/* ================================================================== the PM core API (the main loop / ONU-G call it) */
void omcid_pm_tick(struct omci_ctx *ctx, struct mib *mib, u32 elapsed_ms);
void omcid_pm_interval_end_event(struct omci_ctx *ctx, struct mib *mib);
int  omcid_pm_interval_end(struct omci_ctx *ctx, struct mib *mib, u8 interval_end_time);
int omcid_pm_sync_time(struct omci_ctx *ctx, struct mib *mib);
void omcid_pm_sync_reset(struct omci_ctx *ctx, struct mib *mib);
u8 omcid_pm_interval_end_time(void);

/* the OUTBOUND seam: a Threshold-Crossing Alert is a finished OMCI frame (MIC included) handed to this hook. The alarms/AVC
 * group wires it to omci_tx; the test captures it. NULL = dropped. Returns 0 or <0. */
typedef int (*omcid_pm_notify_fn)(struct omci_ctx *ctx, const u8 *frame, u32 len, void *user);
void omcid_pm_set_notify(omcid_pm_notify_fn fn, void *user, bool extended);
int omcid_pm_tca_frame(u8 *buf, u32 cap, bool extended, u16 class_id, u16 instance, const u8 bitmap[28]);

typedef int (*omcid_pm_iphost_fn)(u16 iphost_me, u32 out[6], void *user);
void omcid_pm_set_iphost_source(omcid_pm_iphost_fn fn, void *user);
struct omcid_pm_iphost_files {
	long (*read)(const char *path, char *buf, u32 cap, void *user);
	void *user;
};
int omcid_pm_iphost_proc(u16 iphost_me, u32 out[6], void *user);
int omcid_pm_proc_counter(const char *text, const char *prefix, const char *name, u32 *out);

enum { OMCID_PMSRC_NONE = 0, OMCID_PMSRC_GEM_RXF_SUM, OMCID_PMSRC_GEM_TXF_SUM, OMCID_PMSRC__N };
const char *omcid_pm_source_word(u8 id);          /* the word of source id (1 ..), NULL for 0 and past the last */
void omcid_pm_persona_class(struct me_class *cls); /* the PM group's actions + shutdown on a persona's PM class (the loader) */

/* ================================================================================ the omci_api PM layer (PURE) */
/* Falcon's own: its bridges, and the quarter hours its driver keeps (thresholds, resets). The counters any chip has are plat_count_get's */
/* Return 0 or <0 (-errno from the device, OMCI_API_ERROR / OMCI_API_NOT_FOUND from a mapper miss); every out pointer is a
 * u64. curr = 1 for the current interval (Get-current-data), 0 for the previous one (Get). */
int omci_api_ethernet_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[14]);
int omci_api_ethernet_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id);
int omci_api_ethernet_pmhd2_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0);
int omci_api_ethernet_pmhd3_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[4]);
int omci_api_ethernet_ds_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id);
int omci_api_ethernet_us_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[4]);
int omci_api_ethernet_us_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id);
int omci_api_mac_bridge_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool reset, bool curr, u32 *learn_discard);
int omci_api_mac_bridge_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0);
int omci_api_mac_bridge_port_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *fwd, u64 *delay,
					   u64 *recv, u64 *recv_discard);
int omci_api_mac_bridge_port_total_get(struct omci_ctx *ctx, u16 me_id, u64 *in_good, u64 *in_discard);
int omci_api_gem_port_pmhd_thr_set(struct omci_ctx *ctx, u32 gpix, u32 a, u32 b, u32 c, u32 d, u32 e);
#define OMCID_PM_GPIX_NONE 0xffffffffu   /* the PMHD's CTP is gone: the GTC reset only */
int omci_api_gem_port_pmhd_cnt_reset(struct omci_ctx *ctx, u32 gpix);
int omci_api_fec_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[5]);
int omci_api_gal_ethernet_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0);
#define PM_EXT_UNAVAILABLE 4
int omci_api_eth_ext_pmhd_total_cnt_get(struct omci_ctx *ctx, u16 parent_class, u16 parent_me, u8 dir, u64 out[14]);

int omci_pm_bp_lan_get(struct omci_ctx *ctx, u16 bp_me_id, u8 *lan);
int omci_pm_gemctp_gpix(struct omci_ctx *ctx, u16 ctp_me_id, u32 *gpix);

#endif /* OMCID_PM_H */
