/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_UNI_H
#define OMCID_UNI_H
#include "omcid.h"
#include "omcid_misc.h"

enum omcid_uni_map { OMCID_UNI_MAP_LCT = 0, OMCID_UNI_MAP_VEIP, OMCID_UNI_MAP_XDSL,
		    OMCID_UNI_MAP_LCT_METER,
		    OMCID_UNI_MAPS };

#define OMCID_ME_F_HIDDEN       0x00000100u

/* G.988 action 18 = Test (omcid.h's OMCI_ACT_TEST is 16 — that is Alarm; reported, not edited). */
#define OMCID_UNI_ACT_TEST 18u

#include "omcid_net_cfg.h"   /* the request's options (omcid_net_ops.h) and their builders; omcid_v6_fmt */
#include "base/base.h"
struct omcid_uni_host {
	void *user;
	long (*uci_get)(void *user, const char *path, char *out, u32 cap); /* `uci -q get`: value length, <0 = none */
	/* netifd's dynamic interface `name` with these options (`network add_dynamic`, replacing one of that name): 0 queued */
	int  (*net_set)(void *user, const char *name, const struct omcid_net_opt *o, u32 n);
	int  (*net_remove)(void *user, const char *name);                /* `network.interface.<name> remove`: 0 queued */
	int  (*if_hwaddr)(void *user, const char *ifname, u8 mac[6]);       /* SIOCGIFHWADDR; 0 ok */
	int  (*if_addr4)(void *user, const char *ifname, int netmask, u8 out[4]); /* SIOCGIFADDR / SIOCGIFNETMASK */
	int  (*if_ll6)(void *user, const char *ifname, u8 out[16]);         /* the interface's IPv6 link-local address */
	long (*read_file)(void *user, const char *path, char *buf, u32 cap);/* /proc/net/route, /etc/resolv.conf */
};
void omcid_iphost_link_up(struct mib *mib);
struct me *omcid_iphost_me(struct mib *mib);
struct me *omcid_iphost_pick(struct mib *mib);
void omcid_iphost_settle(struct omci_ctx *ctx, struct mib *mib);
void omcid_ip6host_link_up(struct mib *mib);
/* THE IP host's MAC (omcid_me_uni.c): the host netdev's own, as ME 134 attribute 2 reads it — the one source of ME 134's MAC and
 * of ME 47 TP type 4's destination-MAC filter. 0 = read; -1 = no host netdev (mac zeroed) */
int omcid_iphost_netdev_mac(u8 mac[6]);
void omcid_uni_host_set(const struct omcid_uni_host *h);   /* NULL = no host (every hook "failed") */
const struct omcid_uni_host *omcid_uni_host_get(void);

/* ============================================================================== omcid_api_uni.c — omci_api (PURE) */
int  omci_api_uni_portmap_init(struct omci_ctx *ctx);
/* this group's private maps (28 / 30 / 31) */
int  omcid_uni_map_index_get(enum omcid_uni_map t, u32 id, u32 *idx);
int  omcid_uni_map_explicit(enum omcid_uni_map t, u32 id, u32 idx);
int  omcid_uni_map_id_remove(enum omcid_uni_map t, u32 id);
void omcid_uni_api_reset(void);
/* GPE LAN-port table helpers (PE 67) */
int omci_api_lan_port_valid_set(struct omci_ctx *ctx, u16 lan, u8 valid);
int omci_api_lan_port_w5b27_set(struct omci_ctx *ctx, u16 lan, u8 v);
int omci_api_lan_port_dot1x_state_set(struct omci_ctx *ctx, u16 lan, u8 v);
int omci_api_lan_port_pppoe_modify(struct omci_ctx *ctx, u16 lan, u8 enable);
int omci_api_lan_port_queue_marking_modify(struct omci_ctx *ctx, u16 lan, u8 cm);
int omci_api_lan_port_interworking_modify(struct omci_ctx *ctx, u16 lan, u8 base_queue, u8 option, u8 index);
#define OMCID_OUTER_TAG_BYTES 4u
int omci_api_lan_frame_extra_set(struct omci_ctx *ctx, u32 lan, u32 extra);
int omci_api_lan_port_cfg_check(struct omci_ctx *ctx, u8 port);   /* 0: the driver knows the port (a link event's first question) */
int omcid_uni_lock(struct omci_ctx *ctx, u16 me_id);     /* an ME 11's port locked (omcid_equip_hooks uni_lock) */
/* the router's port follows the lock of the port the OLT's services are on (omcid_me_uni.c): after a compile, and after an OLT's Set
 * of a port the model shows */
void omcid_uni_lane_follow(struct omci_ctx *ctx, struct mib *mib);
/* VEIP (329) */
int omci_api_veip_create(struct omci_ctx *ctx, u16 me_id);
int omci_api_veip_destroy(struct omci_ctx *ctx, u16 me_id);

void omcid_uni_refresh(struct omci_ctx *ctx, struct mib *mib);
void omcid_uni_refresh_me(struct omci_ctx *ctx, struct mib *mib, struct me *me);

/* Optional platform hooks for IP Host (ME 134 / 347) management netdev & MAC fallback (default "host" / none) */
const char *omcid_plat_mgmt_ifname(void);
const char *omcid_plat_mgmt_device(void);
int omcid_plat_mgmt_mac(u8 mac[6]);

#endif
