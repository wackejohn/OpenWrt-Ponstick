/* SPDX-License-Identifier: GPL-2.0-only */
/* falcon_rows.h — the rows of the Lantiq driver's tables: the table numbers, the 84-byte entry, the fields' places in it and the
 * extended VLAN table's layout. For the files of plat/falcon/ alone (what a VLAN rule does to a frame: omcid_vlan.h). */
#ifndef OMCID_FALCON_ROWS_H
#define OMCID_FALCON_ROWS_H

#include "omcid_vlan.h"
#include "base/base.h"

#define OMCID_GPE_PE_TABLE_MIN          64u
#define OMCID_GPE_TBL_LEARNING_LIMIT    11u
#define OMCID_GPE_TBL_DS_GEM_PORT       25u
#define OMCID_GPE_TBL_US_GEM_PORT       33u
#define OMCID_GPE_TBL_BRIDGE_PORT       65u
#define OMCID_GPE_TBL_PMAPPER           66u
#define OMCID_GPE_TBL_DSCP_DECODING     70u
#define OMCID_GPE_TBL_BRIDGE            76u
#define OMCID_GPE_SZ_LEARNING_LIMIT  4u
#define OMCID_GPE_SZ_DS_GEM_PORT    16u
#define OMCID_GPE_SZ_US_GEM_PORT     8u
#define OMCID_GPE_SZ_BRIDGE_PORT    16u
#define OMCID_GPE_SZ_PMAPPER        12u
#define OMCID_GPE_SZ_DSCP_DECODING   1u
#define OMCID_GPE_SZ_BRIDGE         32u

struct gpe_table_entry {
	u32 id;
	u32 instance;
	u32 index;
	u32 nil;
	u32 data[8];
	u32 hashdata[8];
	u32 result;
};
#define BP_VALID              0, 31, 0x1u
#define BP_TP_TYPE            0,  8, 0x3u
#define BP_TP_POINTER         0,  0, 0xffu
#define BP_METER_ID_EGRESS    1,  7, 0x1ffu
#define BP_METER_ID_INGRESS   2, 23, 0x1ffu
#define BP_EGRESS_COLOR       3, 28, 0x7u
#define BP_INGRESS_COLOR      3, 25, 0x7u
#define BP_BRIDGE_INDEX       3, 16, 0x7u
#define BP_FORWARDING_METHOD  3, 12, 0xfu
#define BP_UMC_FLOOD_DIS_IPV6 3, 10, 0x1u
#define BP_METER_EGRESS_EN    3,  9, 0x1u
#define BP_LOCAL_SWITCHING    3,  8, 0x1u
#define BP_METER_INGRESS_EN   3,  5, 0x1u
#define BP_UMC_FLOOD_DIS      3,  4, 0x1u
#define BP_UUC_FLOOD_DIS      3,  3, 0x1u
#define BP_LEARNING_EN        3,  0, 0x1u
/* gpe_bridge_table (32 B): egress_bridge_port_index<i> = word 5 - i/4, shift (i%4)*8, 7 bits (gte_bridge_egress_*) */
#define BR_FLOODING_EN        6, 16, 0xffffu
/* gpe_learning_limitation_table (4 B) */
#define LL_LEARNING_LIMIT     0, 16, 0xffffu
/* gpe_ds_gem_port_table (16 B): bridge_port_index<i>, i<4: word 0, shift i*8; 4<=i<8: word 1, shift (i-4)*8; 7 bits */
#define DSG_INGRESS_COLOR     2, 26, 0x7u
#define DSG_VALID             3, 31, 0x1u
#define DSG_GEM_PORT_TYPE     3, 20, 0x1u
#define DSG_LAN_PORT_INDEX    3, 17, 0x7u
#define DSG_MAX_BRIDGE_INDEX  3, 12, 0x7u
#define DSG_INTERWORKING_OPT  3,  0, 0x7u
/* gpe_us_gem_port_table (8 B) */
#define USG_QUEUE_MARKING     0, 22, 0x7u
#define USG_VALID             1, 31, 0x1u
/* gpe_pmapper_table (12 B): itp_id<i>, i<4: word 2, shift i*8; 4<=i<8: word 1, shift (i-4)*8; 8 bits */
#define PM_VALID              0, 31, 0x1u
#define PM_UNMARKED_OPT       0, 30, 0x1u
#define PM_DEFAULT_PCP        0,  3, 0x7u
#define PM_DSCP_TABLE_PTR     0,  0, 0x7u
/* gpe_dscp_decoding_table (1 B, u8 bitfields: the byte is the top byte of data word 0) */
#define DSCP_COLOR            0, 28, 0x3u
#define DSCP_DE               0, 27, 0x1u
#define DSCP_PCP              0, 24, 0x7u

static inline u32 gte_get(const struct gpe_table_entry *e, u32 w, u32 shift, u32 mask)
{
	return (e->data[w] >> shift) & mask;
}
static inline void gte_set(struct gpe_table_entry *e, u32 w, u32 shift, u32 mask, u32 v)
{
	e->data[w] = (e->data[w] & ~(mask << shift)) | ((v & mask) << shift);
}
/* indexed fields: entry i of an array of 7- or 8-bit fields packed four to a table word, as the driver lays it out */
static inline u32 gte_bridge_egress_get(const struct gpe_table_entry *e, u32 i)
{ return gte_get(e, 5 - i / 4u, (i % 4u) * 8u, 0x7fu); }
static inline void gte_bridge_egress_set(struct gpe_table_entry *e, u32 i, u32 v)
{ gte_set(e, 5 - i / 4u, (i % 4u) * 8u, 0x7fu, v); }
static inline u32 gte_dsg_bp_get(const struct gpe_table_entry *e, u32 i)
{ return gte_get(e, i / 4u, (i % 4u) * 8u, 0x7fu); }
static inline void gte_dsg_bp_set(struct gpe_table_entry *e, u32 i, u32 v)
{ gte_set(e, i / 4u, (i % 4u) * 8u, 0x7fu, v); }
static inline u32 gte_pm_itp_get(const struct gpe_table_entry *e, u32 i)
{ return gte_get(e, 2 - i / 4u, (i % 4u) * 8u, 0xffu); }
static inline void gte_pm_itp_set(struct gpe_table_entry *e, u32 i, u32 v)
{ gte_set(e, 2 - i / 4u, (i % 4u) * 8u, 0xffu, v); }

int omci_api_table_read(struct omci_ctx *ctx, u32 id, u32 idx, u32 size, struct gpe_table_entry *e);
int omci_api_table_write(struct omci_ctx *ctx, u32 size, struct gpe_table_entry *e);

#define OMCID_GPE_TBL_US_GEM_PORT_ID 33u

/* table-entry fields this group adds ({data word, shift, mask} from OUR DWARF, as above) */
#define USG_EGRESS_QUEUE_INDEX  0,  0, 0xffu
#define USG_METER_EN            0, 31, 0x1u
#define USG_METER_ID            1,  0, 0x1ffu
#define DSG_METER_EN            2,  9, 0x1u
#define DSG_METER_ID            2,  0, 0x1ffu
#define DSG_QUEUE_SEL_MODE      3, 21, 0x1u
#define DSG_EGRESS_QUEUE_OFF    3,  3, 0x7u

#define OMCID_GPE_TBL_LAN_PORT    67u
#define OMCID_GPE_SZ_LAN_PORT     32u
#define LP_EXT_VLAN_INCREMENTAL   3, 20, 0x1u
#define LP_EXT_VLAN_ENABLE_EGRESS 3, 15, 0x1u
#define LP_EXT_VLAN_INDEX_EGRESS  3,  8, 0x7fu
#define LP_EXT_VLAN_ENABLE_INGRESS 3, 7, 0x1u
#define LP_EXT_VLAN_INDEX_INGRESS 3,  0, 0x7fu
#define LP_EXT_VLAN_MC_INDEX_EGRESS  2, 19, 0x7fu
#define LP_EXT_VLAN_MC_INDEX_INGRESS 2,  6, 0x7fu
#define LP_EXT_VLAN_MC_EN_INGRESS    3, 31, 0x1u
#define LP_EXT_VLAN_MC_EN_EGRESS     4, 27, 0x1u
#define USG_EXT_VLAN_INCREMENTAL  0, 19, 0x1u
#define USG_EXT_VLAN_ENABLE       0, 15, 0x1u
#define USG_EXT_VLAN_INDEX        0,  8, 0x7fu
#define DSG_EXT_VLAN_ENABLE       2, 20, 0x1u
#define DSG_EXT_VLAN_INDEX        2, 13, 0x7fu
#define BP_TAGGING_FILTER_EGRESS  1,  0, 0x7fu
#define BP_TAGGING_FILTER_INGRESS 2, 16, 0x7fu
#define BP_EGRESS_UNTAGGED_DROP   3,  7, 0x1u
#define BP_TAGGING_EGRESS_EN      3,  6, 0x1u
#define BP_INGRESS_UNTAGGED_DROP  3,  2, 0x1u
#define BP_TAGGING_INGRESS_EN     3,  1, 0x1u

/* ============================================================================================== driver structs */
#define OMCID_EXT_VLAN_BUF        1044u
#define OMCID_EXT_VLAN_ENTRIES    128u
#define EV_OFF_INDEX      0u
#define EV_OFF_MAX_VLANS  4u
#define EV_OFF_OUT_TPID   8u     /* u16: extended_vlan_tbl word0 bits 31..16 */
#define EV_OFF_IN_TPID    10u    /* u16: word0 bits 15..0 */
#define EV_OFF_W1         12u    /* word1: valid b31, rule pointer b29..16, dscp pointer b2..0 */
#define EV_OFF_RULE(i)    (16u + 8u * (i))
#define EV_OFF_TREAT(i)   (16u + 512u + 8u * (i))
#define EV_OFF_NUM_VALID  1040u

#define LP_VALID           0, 31, 0x1u
#define LP_QUEUE_MARKING   2,  0, 0x7u
#define LP_DOT1X_STATE     4, 28, 0x1u
#define LP_PPPOE_FILTER    4, 26, 0x1u
#define LP_BASE_QUEUE      4,  8, 0xffu
#define LP_IW_OPTION       4,  7, 0x1u
#define LP_IW_INDEX        4,  0, 0x7fu
#define LP_W5_B27          5, 27, 0x1u

#define OMCID_GPE_TBL_SHORT_FWD_MAC 10u

#define SFM_MAC_LOW            0,  0, 0xffffffffu
#define SFM_KEY_CODE           1, 28, 0xfu
#define SFM_BRIDGE_INDEX       1, 24, 0x7u
#define SFM_MAC_HIGH           1,  0, 0xffffu
#define SFM_DYNAMIC_EN         2, 10, 0x1u
#define SFM_BRIDGE_PORT_INDEX  2,  0, 0x7fu
#define SFM_VALID              3, 31, 0x1u
#define BP_EGRESS_FILTER_MASK  1, 16, 0x3ffu
#define BP_DA_FILTER_POINTER   2,  8, 0xffu
#define BP_SA_FILTER_POINTER   2,  0, 0xffu
#define BP_DA_FILTER_MODE      3, 23, 0x3u
#define BP_SA_FILTER_MODE      3, 21, 0x3u

#define OMCID_GPE_TBL_EXC_ETHERTYPE            79u
#define OMCID_LOOPDET_ETHERTYPE                0xfffau

/* the joins' exception: its row, which the header of a frame taken to the CPU names too, and its queue */
#define OMCID_MCC_EXC_QUEUE  176u

#endif /* OMCID_FALCON_ROWS_H */
