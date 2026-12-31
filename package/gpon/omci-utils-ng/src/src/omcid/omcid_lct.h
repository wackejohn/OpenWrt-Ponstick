/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_LCT_H
#define OMCID_LCT_H
#include "omcid.h"
#include "base/base.h"

#define OMCID_LAN_EXC_NO_PORT   0xffu

int omci_api_lan_exception_setup(struct omci_ctx *ctx, u8 lport, u8 profile, u32 ing_set, u32 ing_clr, u32 eg_set,
				 u32 eg_clr);
int omci_api_lan_exception_meter_setup(struct omci_ctx *ctx, u8 lport, u32 meter, u32 enable);
int omci_api_pptp_lct_uni_create(struct omci_ctx *ctx, u16 me_id);
int omci_api_pptp_lct_uni_update(struct omci_ctx *ctx, u16 me_id, u8 admin_state);
int omci_api_pptp_lct_uni_destroy(struct omci_ctx *ctx, u16 me_id);

#endif
