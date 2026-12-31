/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_VLAN_H
#define OMCID_VLAN_H
#include "omcid.h"
#include "omcid_table.h"
#include "base/base.h"

static inline u32 omci_ext_vlan_key(u16 class_id, u16 me_id) { return (u32)class_id << 16 | me_id; }

/* =========================================================== what a row does to a frame (omcid_vlan_rules.c) ====== */
#define OMCID_EXT_VLAN_RULES      64u   /* of one table, one way */
#define EV_ETY_CODES 5u   /* the Ethertype filter codes that name one (G.988 9.3.13) */
#define EVA_SIZE 42u
enum {
	EVA_VALID = 0, EVA_DEF = 2, EVA_TWO = 3, EVA_ONE = 4, EVA_ZERO = 5,
	EVA_O_DE_FILTER = 6, EVA_O_DE_EN = 7, EVA_O_REG_TPID = 8, EVA_O_IN_TPID = 9,
	EVA_O_VID = 10 /* u16 */, EVA_O_VID_EN = 12, EVA_O_PRIO = 13, EVA_O_PRIO_EN = 14,
	EVA_I_DE_FILTER = 15, EVA_I_DE_EN = 16, EVA_I_REG_TPID = 17, EVA_I_IN_TPID = 18,
	EVA_I_VID = 20 /* u16 */, EVA_I_VID_EN = 22, EVA_I_PRIO = 23, EVA_I_PRIO_EN = 24,
	EVA_ETY1 = 25, EVA_ETY2 = 26, EVA_ETY3 = 27, EVA_ETY4 = 28, EVA_ETY5 = 29,
	EVA_TB_TPID = 30, EVA_TB_VID = 32 /* u16 */, EVA_TB = 34,
	EVA_TA_TPID = 35, EVA_TA_VID = 36 /* u16 */, EVA_TA = 38,
	EVA_INNER_NOT_GEN = 39, EVA_OUTER_NOT_GEN = 40, EVA_DISCARD = 41
};

/* a ME 171 table's program as its builder issues it, recorded instead of written (omcid_me_vlan.c: the placement's walk and
 * R5's judge, omcid_overlay.h omcid_ev_prog_*): the upstream and downstream actions in issue order */
struct omcid_ev_prog { u32 nus, nds; u8 us[OMCID_EXT_VLAN_RULES][EVA_SIZE], ds[OMCID_EXT_VLAN_RULES][EVA_SIZE]; };

/* the OMCI filter as the vendor's rule matcher sees it: the 16-byte RX VLAN table row split into 14 values */
enum {
	EVF_O_PRIO, EVF_O_VID, EVF_O_TPID, EVF_I_PRIO, EVF_I_VID, EVF_I_TPID, EVF_ETYPE,
	EVF_T_REMOVE, EVF_T_O_PRIO, EVF_T_O_VID, EVF_T_O_TPID, EVF_T_I_PRIO, EVF_T_I_VID, EVF_T_I_TPID, EVF_NUM
};

int omci_api_ext_vlan_filter2action(struct omci_ctx *ctx, u8 ds_mode, const u32 f[EVF_NUM], u8 ds[EVA_SIZE], u8 us[EVA_SIZE]);
int omci_api_ext_vlan_find_rule(const u32 f[EVF_NUM]);

/* ====================================================================== the ext-VLAN omci_api layer (PURE) ======
 * Return OMCI_API_SUCCESS (0), OMCI_API_ERROR (-1), OMCI_API_NOT_FOUND (-2) or an ioctl's -errno. */
void omci_vlan_api_reset(struct omci_ctx *ctx);   /* what the platform remembers of the tables: nothing any more */
int omci_api_ext_vlan_action_add(struct omci_ctx *ctx, u32 key, u8 ds, u32 entry, const u8 a[EVA_SIZE]);
int omci_api_ext_vlan_rules_open(struct omci_ctx *ctx, u32 key, u8 ds, u32 k);
int omci_api_ext_vlan_rules_close(struct omci_ctx *ctx, u32 key, u8 ds, u32 k);
/* the owner's rows merged into ME 78 inst's own table (omcid_me_vlan.c vtocd_update): true = a merge is in force,
 * *rows the owner's rows it holds, *rc the last merge's result (0 = written) */
bool omcid_me78_merged(u16 inst, u32 *rows, int *rc);
/* ---- a VLAN table, by its key (omci_ext_vlan_key): what the core has decided about it, for the platform to write. not 0: it failed */
bool omci_api_vlan_table_there(u32 key);                                                     /* is it in the chip, upstream or downstream? */
int  omci_api_vlan_table_drop(struct omci_ctx *ctx, u32 key);
/* a ME 171's: made where it is not there yet, upstream and, where `down`, downstream. TPID 0: the OLT set none */
int  omci_api_vlan_table_set(struct omci_ctx *ctx, u32 key, bool down, u16 in_tpid, u16 out_tpid, const u8 dscp_map[24]);
/* a ME 78's, its rules with it: us_mode / ds_mode as attributes 1 and 3. < 0: no room for it · > 0: it is there, its rules are not */
int  omci_api_vlan_tags_set(struct omci_ctx *ctx, u32 key, u8 us_mode, u16 us_tci, u8 ds_mode);
/* GEM port `gem` runs it, in these ways. alone: and no other GEM port */
int  omci_api_vlan_gem(struct omci_ctx *ctx, u32 key, u32 gem, bool up, bool down, bool alone);
/* the GEM ports of a mapper run it, those the mapper has now, and no other */
int  omci_api_vlan_mapper(struct omci_ctx *ctx, u32 key, u32 mapper, bool down);
/* LAN port `lan` runs it, in these ways; key 0: none */
int  omci_api_vlan_lan(struct omci_ctx *ctx, u32 lan, u32 key, bool up, bool down);
int  omci_api_vlan_no_gems(struct omci_ctx *ctx, u32 key);                                   /* no GEM port runs it any more */
/* the end of a table, a ME 171's or a ME 78's: out of the chip, off every port, its LAN port free (omcid_me_vlan.c) */
int  omcid_ev_gone(struct omci_ctx *ctx, u32 key);

int omcid_ev171_update(struct omci_ctx *ctx, u8 assoc, u16 me_id, u16 ptr, u16 in_tpid, u16 out_tpid, const u8 dscp_map[24],
		       u8 ds_mode);   /* omcid_me_vlan.c: the attributes but the rows */
int omci_api_ext_vlan_tag_oper_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 entry, u8 ds_mode);
int omci_api_ext_vlan_tag_oper_table_clear(struct omci_ctx *ctx, u16 me_id, u8 ds_mode);
/* the forward operation's TCI mask (the return) and flag byte (*flags; NULL = not wanted) from the update's own
 * table (two by OMCC version: omcc_mask bit 0x380): flags bit 2 untagged frames pass, 3 / 4 ingress / egress filtering, 5
 * pass on a list match, 6 tagged frames dropped, 7 tagged frames passed. PURE */
u16 omcid_tf_op_mask(u8 fwd_op, u32 omcc_mask, u8 *flags);
/* the filter of bridge port bp. in: frames that come into the bridge by the port, out: those that leave by it, as the OLT says it for a port on
 * the router's side (the platform turns it round for one towards the OLT) */
struct omci_vlan_filter {
	u8 n;
	u16 mask, tci[12];             /* tci: masked */
	bool pass_on_match, tagged_drop, tagged_pass, untagged_drop;
	bool in, out;
};
int omci_api_vlan_filter_set(struct omci_ctx *ctx, u16 me_id, u32 bp, const struct omci_vlan_filter *f);
int omci_api_vlan_filter_clear(struct omci_ctx *ctx, u16 me_id, const u32 *bp);   /* bp NULL: the port is gone */
int omcid_ev78_update(struct omci_ctx *ctx, u16 me_id, u8 us_mode, u16 us_tci, u8 ds_mode, u8 assoc, u16 ptr);   /* omcid_me_vlan.c */
int omci_api_sce_common_ip_handling(struct omci_ctx *ctx, u8 en);

bool omci_olt_vendor_is(struct omci_ctx *ctx, const char *four);

/* the ME 171 group state (omcid_me_vlan.c) */
#define OMCID_EV_INST_MAX  16u


#endif
