/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_MISC_H
#define OMCID_MISC_H
#include "omcid.h"
#include "base/base.h"

enum omci_result omcid_rdebug_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				  struct omci_rsp *rsp);

/* ================================================================================ omcid_api_misc.c ========== */
int omci_api_mac_mc_port_modify(struct omci_ctx *ctx, u32 bridge_idx, u32 slot, u32 port_add, u32 igmp, const u8 mac[6]);
u32  omcid_bridge_iphost_list_get(void);
void omcid_bridge_iphost_list_set(u32 v);
int  omcid_bridge_iphost_follow(struct omci_ctx *ctx, struct mib *mib);
int omci_api_mac_bridge_port_filter_preassign_table_update(struct omci_ctx *ctx, u16 me_id, const u8 f[10]);
int omci_api_mac_bridge_port_filter_preassign_table_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_mac_bridge_port_filter_table_entry_add(struct omci_ctx *ctx, u16 me_id, u32 list_in, const u8 mac[6],
						     u32 *list_out);
int omci_api_mac_bridge_port_filter_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 list_in, const u8 mac[6],
							u32 *list_out);
int omci_api_mac_bridge_port_filter_assign(struct omci_ctx *ctx, u16 me_id, u16 bridge_me_id, u32 list_id, u8 is_sa,
					   u8 mode);
#define OMCID_BRIDGE_TABLE_ROWS 1024u
int omci_api_mac_bridge_port_bridge_table_data_bridge_table_get(struct omci_ctx *ctx, u16 me_id, u16 bridge_me_id,
								u8 *out, u32 cap, u32 *count);
int omci_api_mac_bridge_port_bridge_table_data_destroy(struct omci_ctx *ctx, u16 me_id);   /* stock: print, 0 */
int omci_api_dot1_rate_limiter_update(struct omci_ctx *ctx, u16 me_id);

/* ================================================================================ omcid_me_misc.c =========== */
typedef int (*omcid_uboot_get_fn)(const char *name, char *out, u32 len);
void omcid_misc_set_uboot_get(omcid_uboot_get_fn fn);
bool omcid_misc_read_hook(struct mib *mib, const struct me *me, u8 *data);
u8 omcid_misc_credentials_status(void);

#endif /* OMCID_MISC_H */
