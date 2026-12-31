/* SPDX-License-Identifier: GPL-2.0-only */
#include "plat/falcon/falcon.h"
#include "omcid_uni.h"
#include "omcid_qos.h"   /* omci_api_uni2lan / plat_port_of (one copy) */
#include "../common/omng_host_lane.h"
#include "base/base.h"
#include <string.h>


/* ===================================================================================== portmap + uni2lan == */

int omci_api_uni_portmap_init(struct omci_ctx *ctx)
{
	struct onu_portmap pm;
	int rc;
	memset(&pm, 0, sizeof pm);
	rc = omci_api_issue(ctx, OMCID_IOC_ONU_PORTMAP_GET, &pm, (u32)sizeof pm);
	if (rc != 0)
		return rc;
	_Static_assert(sizeof pm == sizeof ctx->plat->portmap, "struct plat holds the driver's port map");
	if (!ctx->plat)
		return 0;
	memcpy(&ctx->plat->portmap, &pm, sizeof pm);
	if (ctx->plat->portmap.cnt_lport > sizeof ctx->plat->portmap.map)
		ctx->plat->portmap.cnt_lport = (u8)sizeof ctx->plat->portmap.map;   /* ours: the map holds 11 (the driver clamps to 11 too) */
	return 0;
}

/* ========================================================================== GPE LAN-port table (PE 67) == */
static int lp_rmw(struct omci_ctx *ctx, u16 lan, u32 w, u32 shift, u32 mask, u32 v)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, w, shift, mask, v);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

int omci_api_lan_port_valid_set(struct omci_ctx *ctx, u16 lan, u8 valid)
{
	return lp_rmw(ctx, lan, LP_VALID, valid & 1u);
}

int omci_api_lan_port_w5b27_set(struct omci_ctx *ctx, u16 lan, u8 v)
{
	return lp_rmw(ctx, lan, LP_W5_B27, v & 1u);
}

int omci_api_lan_port_dot1x_state_set(struct omci_ctx *ctx, u16 lan, u8 v)
{
	return lp_rmw(ctx, lan, LP_DOT1X_STATE, v == 0 ? 1u : 0u);
}

int omci_api_lan_port_pppoe_modify(struct omci_ctx *ctx, u16 lan, u8 enable)
{
	return lp_rmw(ctx, lan, LP_PPPOE_FILTER, enable & 1u);
}

int omci_api_lan_port_queue_marking_modify(struct omci_ctx *ctx, u16 lan, u8 cm)
{
	return lp_rmw(ctx, lan, LP_QUEUE_MARKING, cm & 7u);
}

int omci_api_lan_port_interworking_modify(struct omci_ctx *ctx, u16 lan, u8 base_queue, u8 option, u8 index)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LP_BASE_QUEUE, base_queue);
	gte_set(&e, LP_IW_OPTION, option & 1u);
	gte_set(&e, LP_IW_INDEX, index & 0x7fu);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

/* ===================================================================================== PPTP Ethernet UNI == */
static int lan_cfg_get(struct omci_ctx *ctx, u8 port, struct lan_port_cfg_751 *c)
{
	memset(c, 0, sizeof *c);
	c->index = port;
	return omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_GET, c, (u32)sizeof *c);
}

int omci_api_lan_port_cfg_check(struct omci_ctx *ctx, u8 port)
{
	struct lan_port_cfg_751 cfg;
	return lan_cfg_get(ctx, port, &cfg);
}

#define LAN_FS_PORTS 4u        /* (ONU_GPE_MAX_ETH_UNI) */
#define LAN_FS_MAX   9990u     /* (mod_onu's ONU_GPE_MAX_ETHERNET_FRAME_LENGTH: lan_port_cfg_set refuses more) */
static struct { bool known; u16 base; u8 extra; } g_lan_fs[LAN_FS_PORTS];

static u16 lan_frame_size(u32 lan, u16 base)
{
	u32 v = base;
	if (lan < LAN_FS_PORTS) {
		g_lan_fs[lan].known = true;
		g_lan_fs[lan].base = base;
		v += g_lan_fs[lan].extra;
	}
	return (u16)(v > LAN_FS_MAX && base <= LAN_FS_MAX ? LAN_FS_MAX : v);
}

int omci_api_lan_frame_extra_set(struct omci_ctx *ctx, u32 lan, u32 extra)
{
	struct lan_port_cfg_751 cfg;
	u8 port;
	int rc;
	if (lan >= LAN_FS_PORTS || g_lan_fs[lan].extra == extra)
		return 0;
	g_lan_fs[lan].extra = (u8)extra;
	if (!g_lan_fs[lan].known)
		return 0;   /* (ME 11 has not configured the port yet: its configuration carries it) */
	rc = plat_port_of(ctx->plat, (u8)lan, &port);
	if (rc == 0)
		rc = lan_cfg_get(ctx, port, &cfg);
	if (rc != 0 || cfg.mode == 0)
		return rc;   /* (a port not configured yet: pptp_config skips it too) */
	cfg.max_frame_size = lan_frame_size(lan, g_lan_fs[lan].base);
	return omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_SET, &cfg, (u32)sizeof cfg);
}

static int lan_status_get(struct omci_ctx *ctx, u8 port, struct lan_port_status *s)
{
	memset(s, 0, sizeof *s);
	s->index = port;
	return omci_api_issue(ctx, OMCID_IOC_LAN_PORT_STATUS_GET, s, (u32)sizeof *s);
}

static int lan_port_idx_issue(struct omci_ctx *ctx, u32 cmd, u8 port)
{
	struct lan_port_index i = { port };
	return omci_api_issue(ctx, cmd, &i, (u32)sizeof i);
}

static u8 host_port(struct omci_ctx *ctx)
{
	u8 port = 0;
	if (plat_port_of(ctx->plat, 0, &port) != 0)
		port = 0;
	return port;
}

int plat_host_port_on(struct plat *p)
{
	return falcon_said(lan_port_idx_issue(p->ctx, OMCID_IOC_LAN_PORT_ENABLE, host_port(p->ctx)));
}

int plat_port_present(struct plat *p, u32 uni)
{
	struct lan_port_cfg_751 c;
	u8 port;
	if (plat_port_of(p, uni, &port) != 0)
		return 1;
	if (lan_cfg_get(p->ctx, port, &c) != 0)
		return 0;
	return c.mode != 0 ? 1 : 0;
}

int plat_port_drop(struct plat *p, u32 uni)
{
	struct lan_port_cfg_751 c;
	u8 port;
	int rc = plat_port_of(p, uni, &port);
	if (rc != 0)
		return rc;
	if (port == host_port(p->ctx))
		return 0;
	(void)omci_api_lan_port_valid_set(p->ctx, (u16)uni, 0);
	rc = lan_cfg_get(p->ctx, port, &c);
	if (rc != 0 || c.mode == 0)
		return falcon_said(rc);
	c.uni_port_en = 0;
	return falcon_said(omci_api_issue(p->ctx, OMCID_IOC_LAN_PORT_CFG_SET, &c, (u32)sizeof c));
}

int plat_port_set(struct plat *p, u32 uni, const struct plat_port *want)
{
	struct omci_ctx *ctx = p ? p->ctx : NULL;
	struct lan_port_capability_cfg cap_old, cap;
	struct lan_port_cfg_751 cfg_old, cfg;
	struct lan_loop_cfg loop_old, loop;
	struct gpe_cfg gpe_old, gpe;
	u8 port;
	bool ok, host;
	int rc = plat_port_of(p, uni, &port);
	if (rc != 0)
		return rc;
	memset(&cap_old, 0, sizeof cap_old);
	cap_old.index = port;
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CAP_GET, &cap_old, (u32)sizeof cap_old);
	if (rc != 0)
		return PLAT_FAILED;
	cap = cap_old;
	rc = lan_cfg_get(ctx, port, &cfg_old);
	if (rc != 0)
		return PLAT_FAILED;
	cfg = cfg_old;
	if (cfg.mode == 0)
		return 0;                       /* "lan port %d isn't configured yet, skip configuration" */
	memset(&loop_old, 0, sizeof loop_old);
	loop_old.index = port;
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_CFG_GET, &loop_old, (u32)sizeof loop_old);
	if (rc != 0)
		return PLAT_FAILED;
	loop = loop_old;
	memset(&gpe_old, 0, sizeof gpe_old);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_CFG_GET, &gpe_old, (u32)sizeof gpe_old);
	if (rc != 0)
		return PLAT_FAILED;
	gpe = gpe_old;

	if (want->loop == 0 || want->loop == 3) {
		u32 v = want->loop == 3 ? 1u : 0u;
		if (cfg.mode == 5) {
			loop.mac_egress_loop_en = v;
		} else {
			loop.phy_egress_loop_en = v;
			loop.mac_swap_en = v;
		}
	} else {
		return PLAT_FAILED;                      /* "loopback error" */
	}

	switch (want->type) {
	case 0:  ok = true; break;
	case 22: ok = cfg.speed_mode == 1; break;
	case 23: ok = cfg.speed_mode - 2u < 2u; break;
	case 24: ok = cfg.speed_mode - 1u < 2u; break;
	case 47: ok = cfg.speed_mode - 1u < 2u || cfg.speed_mode - 4u < 2u; break;
	default: return PLAT_FAILED;                 /* "unsupported expected type" */
	}
	if (!ok)
		return PLAT_FAILED;                      /* "expected type %d mismatches speed %d" */

#define CAP5(f, h, m10, m100, m1000) \
	do { cap.full_duplex = (f); cap.half_duplex = (h); cap.mbit_10 = (m10); cap.mbit_100 = (m100); cap.mbit_1000 = (m1000); } while (0)
#define LANE_TBI_AUTO() \
	do { cfg.gmux_mode = OMNG_HOST_LANE_GMUX; cfg.mode = OMNG_HOST_LANE_MODE; cfg.duplex_mode = OMNG_HOST_LANE_DUPLEX; \
	     cfg.flow_control_mode = OMNG_HOST_LANE_FLOW_NONE; cfg.speed_mode = OMNG_HOST_LANE_SPEED; \
	     cfg.autoneg_mode = OMNG_HOST_LANE_ANEG; } while (0)
	host = port == host_port(ctx);
	switch (want->rate) {
	case 0x00:
		CAP5(1, 1, 1, 1, 1);
		LANE_TBI_AUTO();
		break;
	case 0x01: CAP5(1, 0, 1, 0, 0); break;
	case 0x02: CAP5(1, 0, 0, 1, 0); break;
	case 0x03:
		CAP5(1, 0, 0, 0, 1);
		cfg.gmux_mode = 4; cfg.mode = 14; cfg.duplex_mode = 1; cfg.flow_control_mode = 4; cfg.speed_mode = 4;
		cfg.autoneg_mode = 0;
		break;
	case 0x04: CAP5(1, 0, 1, 1, 1); break;
	case 0x10: CAP5(1, 1, 1, 0, 0); break;
	case 0x11: CAP5(0, 1, 1, 0, 0); break;
	case 0x12: CAP5(0, 1, 0, 1, 0); break;
	case 0x13: CAP5(0, 1, 0, 0, 1); break;
	case 0x14: CAP5(0, 1, 1, 1, 1); break;
	case 0x20: CAP5(1, 1, 0, 0, 1); break;
	case 0x30: CAP5(1, 1, 0, 1, 0); break;
	default:   return PLAT_FAILED;               /* "auto_detect_cfg error" */
	}
#undef CAP5
	if (host) {
		cfg.gmux_mode = cfg_old.gmux_mode;
		cfg.mode = cfg_old.mode;
		cfg.duplex_mode = cfg_old.duplex_mode;
		cfg.flow_control_mode = cfg_old.flow_control_mode;
		cfg.speed_mode = cfg_old.speed_mode;
		cfg.autoneg_mode = cfg_old.autoneg_mode;
	}
#undef LANE_TBI_AUTO

	(void)omci_api_lan_port_pppoe_modify(ctx, (u16)uni, want->pppoe_only);
	cfg.max_frame_size = lan_frame_size(uni, want->frame_max);
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_SET, &cfg, (u32)sizeof cfg);
	if (rc != 0)
		goto restore_cfg;
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CAP_SET, &cap, (u32)sizeof cap);
	if (rc != 0 && rc != -6006)
		goto restore_cfg;
	gpe.pdu_size_max_eth = want->frame_max;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_CFG_SET, &gpe, (u32)sizeof gpe);
	if (rc != 0) {
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_CFG_SET, &gpe_old, (u32)sizeof gpe_old);
		(void)omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CAP_SET, &cap_old, (u32)sizeof cap_old);
		goto restore_cfg;
	}
	loop.index = port;
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_CFG_SET, &loop, (u32)sizeof loop);
	if (rc != 0)
		goto restore_loop;
	return 0;
restore_cfg:
	(void)omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_SET, &cfg_old, (u32)sizeof cfg_old);
restore_loop:
	(void)omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_CFG_SET, &loop_old, (u32)sizeof loop_old);
	return PLAT_FAILED;
}

int plat_port_on(struct plat *p, u32 uni, bool on, struct plat_link *l)
{
	/* link_status 2 to 5 = up at 10, 100, 1000, 2500 Mbit/s; phy_duplex 2 = half */
	static const u16 mbit[] = { 0, 0, 10, 100, 1000, 2500 };
	struct lan_port_status st;
	u8 port;
	int rc = plat_port_of(p, uni, &port);
	if (rc != 0)
		return rc;
	if (lan_status_get(p->ctx, port, &st) != 0)
		return PLAT_FAILED;
	if ((st.uni_port_en != 0) != on)
		return falcon_said(lan_port_idx_issue(p->ctx, on ? OMCID_IOC_LAN_PORT_ENABLE : OMCID_IOC_LAN_PORT_DISABLE, port));
	*l = (struct plat_link){ st.link_status >= 2u, st.phy_duplex == 2u, st.link_status < ARRAY_LEN(mbit) ? mbit[st.link_status] : 0u };
	return 1;
}

int plat_port_pass(struct plat *p, u32 uni, enum plat_pass what)
{
	int rc = 0;
	if (what != PLAT_PASS_MODULE)
		rc = omci_api_lan_port_valid_set(p->ctx, (u16)uni, what == PLAT_PASS_ALL);
	if (rc == 0 && what != PLAT_PASS_NONE)
		rc = omci_api_lan_port_w5b27_set(p->ctx, (u16)uni, what == PLAT_PASS_MODULE);
	return falcon_said(rc);
}

int plat_port_works(struct plat *p, u32 uni, bool *works)
{
	struct lan_port_cfg_751 c;
	u8 port;
	int rc = plat_port_of(p, uni, &port);
	if (rc != 0)
		return rc;
	rc = lan_cfg_get(p->ctx, port, &c);
	if (rc != 0 && rc != -6012)
		return PLAT_FAILED;
	*works = rc == 0 && c.mode != 0;
	return 0;
}

int plat_port_type(struct plat *p, u32 uni, u8 *type)
{
	struct lan_port_cfg_751 c;
	u8 port;
	int rc = plat_port_of(p, uni, &port);
	if (rc != 0)
		return rc;
	rc = lan_cfg_get(p->ctx, port, &c);
	if (rc != 0 && rc != -6012)
		return PLAT_FAILED;
	if (rc != 0) {
		*type = 0;
		return 0;
	}
	switch (c.speed_mode) {
	case 1: *type = 22; break;
	case 2: case 3: *type = 23; break;
	case 4: case 5: *type = 47; break;
	case 0:
		*type = (c.mode == 2 || c.mode - 6u < 2u || c.mode - 10u < 4u) ? 24 : 47;
		break;
	default:
		return PLAT_FAILED;
	}
	return 0;
}

int plat_port_auth_off(struct plat *p, u32 uni)
{
	struct lan_port_802_1x_auth_cfg cfg = { uni, 0 };
	return falcon_said(omci_api_issue(p ? p->ctx : NULL, OMCID_IOC_LAN_PORT_802_1X_AUTH_CFG_SET, &cfg, (u32)sizeof cfg));
}


