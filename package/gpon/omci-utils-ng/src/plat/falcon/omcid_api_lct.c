/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_api_lct.c — ME 83 PPTP LCT UNI's calls (omcid_lct.h, omcid_me_lct.c): the local craft terminal's exception meter, and the
 * LAN port's exception profile, which the loop detection and the router-frame observer change too. */
#include "plat/falcon/falcon.h"
#include "omcid_lct.h"
#include "omcid_qos.h"
#include "omcid_uni.h"
#include "base/base.h"
#include <string.h>

int omci_api_lan_exception_setup(struct omci_ctx *ctx, u8 lport, u8 profile, u32 ing_set, u32 ing_clr, u32 eg_set,
				 u32 eg_clr)
{
	struct gpe_exception_profile_cfg p;
	struct gpe_lan_exception_cfg_751 l;
	int rc;
	memset(&p, 0, sizeof p);
	p.exception_profile = profile;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXC_PROFILE_CFG_GET, &p, sizeof p);
	if (rc != 0)
		return rc;
	p.ingress_exception_mask = (p.ingress_exception_mask | ing_set) & ~ing_clr;
	p.egress_exception_mask = (p.egress_exception_mask | eg_set) & ~eg_clr;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXC_PROFILE_CFG_SET, &p, sizeof p);
	if (rc != 0 || lport == OMCID_LAN_EXC_NO_PORT)
		return rc;
	memset(&l, 0, sizeof l);
	l.lan_port_index = lport;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_GET, &l, sizeof l);
	if (rc != 0)
		return rc;
	l.lan_port_index = lport;
	l.exception_profile = profile;
	return omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_SET, &l, sizeof l);
}

int omci_api_lan_exception_meter_setup(struct omci_ctx *ctx, u8 lport, u32 meter, u32 enable)
{
	struct gpe_lan_exception_cfg_751 l;
	int rc;
	memset(&l, 0, sizeof l);
	l.lan_port_index = lport;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_GET, &l, sizeof l);
	if (rc != 0)
		return rc;
	l.lan_port_index = lport;
	l.uni_except_meter_id = meter;
	l.uni_except_meter_enable = enable;
	return omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_SET, &l, sizeof l);
}

/* uni2lan (error -> returned); explicit_map 28 (me_id -> lport; error -> returned); a meter already mapped (29)
 * -> 0; else METER_CREATE ("lan lct meter create failed"), explicit_map 29, METER_CFG_SET ("... config failed"), then the
 * LAN port's exception meter enabled ("... setup failed"). Each failure is returned as the call gave it. */
int omci_api_pptp_lct_uni_create(struct omci_ctx *ctx, u16 me_id)
{
	struct gpe_meter_cfg m;
	u32 meter = 0;
	u8 lport = 0;
	int rc;
	rc = omci_api_uni2lan(ctx, me_id, &lport);
	if (rc != 0)
		return rc;
	rc = omcid_uni_map_explicit(OMCID_UNI_MAP_LCT, me_id, lport);
	if (rc != 0)
		return rc;
	if (omcid_uni_map_index_get(OMCID_UNI_MAP_LCT_METER, me_id, &meter) == OMCI_API_SUCCESS)
		return 0;
	rc = omci_api_meter_create(ctx, &meter);
	if (rc != 0)
		return rc;
	rc = omcid_uni_map_explicit(OMCID_UNI_MAP_LCT_METER, me_id, meter);
	if (rc != 0)
		return rc;
	memset(&m, 0, sizeof m);
	m.index = meter;
	m.cir = m.pir = OMCID_LCT_METER_RATE;
	m.cbs = m.pbs = OMCID_LCT_METER_BURST;
	m.color_aware = 0;
	m.mode = OMCID_LCT_METER_MODE;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, sizeof m);
	if (rc != 0)
		return rc;
	return omci_api_lan_exception_meter_setup(ctx, lport, meter, 1);
}

int omci_api_pptp_lct_uni_update(struct omci_ctx *ctx, u16 me_id, u8 admin_state)
{
	u8 lport = 0;
	int rc = omci_api_uni2lan(ctx, me_id, &lport);
	if (rc != 0)
		return rc;
	return omci_api_lan_exception_setup(ctx, lport, OMCID_LCT_EXC_PROFILE,
					    admin_state == 0 ? OMCID_LCT_EXC_MASK : 0u,
					    admin_state == 0 ? 0u : OMCID_LCT_EXC_MASK, 0, 0);
}

int omci_api_pptp_lct_uni_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 lport = 0, meter = 0;
	int rc = omcid_uni_map_index_get(OMCID_UNI_MAP_LCT, me_id, &lport);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	if (omcid_uni_map_index_get(OMCID_UNI_MAP_LCT_METER, me_id, &meter) == OMCI_API_SUCCESS) {
		rc = omci_api_lan_exception_meter_setup(ctx, (u8)lport, meter, 0);   /* the low byte */
		if (rc != 0)
			return rc;
		rc = omci_api_meter_delete(ctx, (u8)meter);
		if (rc != 0)
			return rc;
		rc = omcid_uni_map_id_remove(OMCID_UNI_MAP_LCT_METER, me_id);
		if (rc != 0)
			return rc;
	}
	return omcid_uni_map_id_remove(OMCID_UNI_MAP_LCT, me_id);
}
