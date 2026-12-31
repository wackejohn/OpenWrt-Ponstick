/* SPDX-License-Identifier: GPL-2.0-only */
/* falcon.h — the Lantiq driver as omcid's layer plat/falcon/ sees it: the requests' numbers, the structs they carry and the calls
 * that issue them. The files of this directory include it; the core never does. The rows of the driver's tables: falcon_rows.h. */
#ifndef OMCID_FALCON_H
#define OMCID_FALCON_H

#define OMCID_DRIVER_DOOR   /* omcid.h: this file may call the driver. Include falcon.h first */
#include "omcid.h"
#include "plat/falcon/falcon_rows.h"
#include "base/base.h"

/* ============================================================================================== the platform's own (omcid_plat.h)
 * /dev/onu0 and /dev/optic0, each open twice: the requests go to the one, the events are read from the other (each open file has an
 * event queue of its own). */
struct plat {
	struct omci_ctx *ctx;      /* omcid's context: the ME handlers' way through this directory (omci_api_*) starts from it */
	int onu_fd, onu_fd_nfc;    /* /dev/onu0: requests and the OMCI send · events */
	int optic_fd, optic_fd_nfc;
	/* the seams behind omci_api_issue*: the daemon's dev_ctl, or a test's recorder. NULL = nothing is asked, 0 is answered;
	 * dev_issue_fd NULL = the two others by the file. The two devices' request numbers overlap: the caller chooses the device */
	int  (*dev_issue)(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);
	int  (*dev_issue_optic)(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);
	int  (*dev_issue_fd)(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size);
	void *dev_user;            /* a test's */
	int  sfp_fd[2];            /* /dev/sfp_eeprom0, 1: opened at the first read */
	u32  cap[7];
	struct { u8 cnt_lport; u8 map[11]; } portmap;   /* the model's UNI -> the driver's LAN port */
	/* right before a start switches the line on, never for a line that is on already: waits for the laser and fills s; NULL = nothing */
	void (*before_line)(struct plat *p, struct plat_started *s);
	u64  (*now_ms)(void);
	bool optic_popped;         /* plat_event: this pass has read the optic queue, one element a pass */
	/* the frames taken to the CPU: the socket on "exc" (-1: not open), opened by the first wish for joins, and the last frame with its header */
	int  exc_fd;
	bool exc_popped;
	int  (*exc_open)(struct plat *p);
	int  (*exc_send)(struct plat *p, const u8 *frame, u32 len);
	const u8 *exc_buf;
	u32  exc_len;
	u8   watch_prof;           /* the exception profile the router's port is bound to, as the last look read it */
	/* a frame whose address the chip cannot learn: goes on, or is dropped (omcid_api_bridge.c bp_limit_holds) */
	enum { FULL_FWD_UNKNOWN, FULL_FWD_OFF, FULL_FWD_ON, FULL_FWD_DOUBT } full_fwd;   /* as the chip has it. DOUBT: a write of it failed */
	u32  bp_limited[4];        /* a bit for each bridge port whose row has an address limit */
};
/* the driver's answer in the words of the border (omcid_plat.h): its number goes no further than this directory */
static inline int falcon_said(int rc) { return rc == 0 ? PLAT_OK : PLAT_FAILED; }
#define FALCON_EXC_MAX 2048u

#define OMCID_UT_EXC_PPPOE_BC  13u      /* the exception offsets (drv_onu_resource_gpe.h) */
#define OMCID_UT_EXC_DHCP      20u
#define OMCID_UT_EXC_PPPOE     26u
#define OMCID_UT_EXC_MASK      ((1u << OMCID_UT_EXC_PPPOE_BC) | (1u << OMCID_UT_EXC_DHCP) | (1u << OMCID_UT_EXC_PPPOE))
#define OMCID_UT_LAN_PORT      0u       /* the router's port: lport 0, the module's one Ethernet port */
#define OMCID_UT_GEM_PROFILE   5u       /* every GEM port's (omcid_qos.h OMCID_EXC_PROFILE_GEM, omcid_api_gem.c binds it) */
#define OMCID_UT_EXC_QUEUE_LO  176u     /* the queues the "exc" netdev reads: CPU egress port 0x46's */
#define OMCID_UT_EXC_QUEUE_HI  183u

/* one frame as it came by "exc", its header read (omcid_api_untag.c); it is what plat_frame_pass sends on */
void falcon_frame(struct plat *p, const u8 *d, u32 len, struct plat_frame *f);
#if defined(NG_SYS)
int  falcon_exc_open(struct plat *p);                               /* omcid_sys_exc.c */
int  falcon_exc_event(struct plat *p, struct plat_event *e);
#endif
#define OMCID_CAP_MAX_BRIDGE_PORT 4u

/* ============================================================================================== the one door to the driver
 * Every request of the layer goes through omci_api_issue (/dev/onu0), omci_api_issue_optic (/dev/optic0) or omci_api_issue_fd (one
 * of the four open files). */
int omci_api_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);
int omci_api_issue_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);   /* /dev/optic0 (ANI-G) */
/* the open files */
#define OMCID_FD_ONU      0
#define OMCID_FD_OPTIC    1
#define OMCID_FD_ONU_EV   2
#define OMCID_FD_OPTIC_EV 3
int  omci_api_issue_fd(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size);
#if defined(NG_SYS)
int dev_ctl(int fd, u32 cmd, void *p_data, u32 data_sz);
void falcon_light_wait(struct plat *p, struct plat_started *s);   /* struct plat's before_line on the module (omcid_sys_laser.c) */
#endif

#define OMCID_IOC_OMCI_SEND    0x87c00424u
#define OMCID_IOC_EVENT_FIFO   0x400802c8u
#define OMCID_IOC_EVENT_ENABLE 0x800402c9u
#define OMCID_IOC_EVENT_GETEN  0x400402cau
#define OMCID_DEV_ONU   "/dev/onu0"
#define OMCID_DEV_OPTIC "/dev/optic0"

/* an element of the event queues -> the header's event (omcid_event.c). data = what follows the element's id and length */
#define OMCID_ONU_EV_PLOAM_STATE        3u  /* {state, the one before, ms}: 32-bit words in the wire's order, as every payload here */
#define OMCID_EV_OMCI                   4u  /* {length + 4, the message} */
#define OMCID_ONU_EV_LINK_STATE_CHANGE 13u  /* {port, old, new, speed, duplex} */
#define OMCID_EV_INTERVAL_END          14u
#define OMCID_ONU_EV_ALARM             18u  /* {kind 0 = signal degrade / 1 = signal fail, active} */
#define OMCID_ONU_EV_LAN_PORT_INIT     20u  /* {port, ready} */
#define OMCID_ONU_EV_LAN_LOOP_DETECT   21u  /* {port} */
#define OMCID_OPTIC_EV_ALARM            4u  /* the optic driver's queue: {code, active} */
void falcon_onu_event(struct plat *p, u32 id, const u8 *data, u32 len, struct plat_event *e);
void falcon_optic_event(struct plat *p, u32 id, const u8 *data, u32 len, struct plat_event *e);
bool falcon_alarm_held(u32 code, bool active);       /* the driver's alarm 8 / 9, kept back while its limits say nothing about this laser? */
int  falcon_held_event(struct plat_event *e);        /* plat_event of fd -1: one that still stands (omcid_api_equip.c) */

/* the driver's command lines, text in and text out (omcid_sys_text.c). The reply stands until the next call; NULL = none */
const char *falcon_text(int fd, bool optic, const char *cmd);
/* the reply of `onurg 32 <register>` -> its value; the decimal after " key=" in a reply, "?" when there is none */
bool falcon_text_reg(const char *reply, u32 *value);
void falcon_text_pick(const char *reply, const char *key, char out[12]);
/* plat_eeprom_get's request, built and read back; ioctl = the device's, or a test's: >= 0 = answered */
int falcon_eeprom_get(int (*ioctl)(void *user, u32 page, u32 cmd, void *payload, u32 size), void *user, u32 page, u16 at, u8 *buf, u16 len);
int  omci_api_event_start(struct omci_ctx *ctx);   /* event mask, OMCI MT mask, optic event */
int  omci_api_start_resume(struct omci_ctx *ctx);  /* plat_start with the line already up: the meter record + SCE */

#define OMCID_IOC_GPE_CFG_SET      0x80200401u
#define OMCID_IOC_GPE_CFG_GET      0x40200402u
#define OMCID_IOC_GPE_TCONT_CREATE 0x8008041bu
#define OMCID_IOC_GPE_TCONT_SET    0x8010041cu
#define OMCID_IOC_GPE_TCONT_GET    0xc010041du
#define OMCID_IOC_GPE_TCONT_DELETE 0x8004041eu  /* DATA: abi751 GPE nr 0x1e, IOW, tcont_idx 4 B */
#define OMCID_IOC_GPE_GEM_PORT_ADD    0xc01c0404u
#define OMCID_IOC_GPE_GEM_PORT_DELETE 0x80040405u
#define OMCID_IOC_GPE_GEM_PORT_GET    0xc01c0406u /* DATA: abi751 GPE nr 0x06, IOWR, gpe_gem_port 28 B */
#define OMCID_IOC_GPE_GEM_PORT_SET    0x801c045cu

#define OMCID_IOC_GPE_TABLE_ENTRY_SET 0x80540500u
#define OMCID_IOC_GPE_TABLE_ENTRY_GET 0xc0540501u
#define OMCID_IOC_GPE_AGING_TIME_SET  0x8004051bu

struct gpe_tcont_cfg {
	u32 epn;
	u32 policy;
};
struct gpe_tcont {       /* 16 B — GPE_TCONT_SET/GET (DATA: DWARF gpe_tcont byte_size=16) */
	u32 tcont_idx;        /* 0x00 T-CONT index == the related T-CONT ME id (DATA: DWARF comment) */
	u32 alloc_id;         /* 0x04 allocation ID */
	u32 reg_egress_port;
	u32 pre_egress_port;  /* 0x0c preempting egress port */
};
struct gpe_gem_port {    /* 28 B — GPE_GEM_PORT_ADD/GET/SET (DATA: DWARF gpe_gem_port byte_size=28) */
	u32 gem_port_id;      /* 0x00 */
	u32 gem_port_index;   /* 0x04 gpix (driver-assigned) */
	u32 gem_port_is_omci; /* 0x08 */
	u32 gem_port_is_mc;   /* 0x0c */
	u32 data_direction;   /* 0x10 1=US, 2=DS, 3=both (enum gpe_direction; bitmask per 4.5.0) */
	u32 gem_port_enable;  /* 0x14 */
	u32 encryption_enable;/* 0x18 */
};
struct gpe_cfg {         /* 32 B — GPE_CFG_GET/SET (DATA: DWARF gpe_cfg byte_size=32) */
	u32 gem_blk_len;          /* 0x00 */
	u32 gem_payload_size_max; /* 0x04 the sole attribute GAL-Ethernet-profile drives */
	u32 pdu_size_max_eth;     /* 0x08 */
	u32 pdu_size_max_omci;    /* 0x0c */
	u32 pdu_size_max_ip;      /* 0x10 */
	u32 pdu_size_max_mpls;    /* 0x14 */
	u32 dbru_dbg_mode;        /* 0x18 */
	u32 aging_time;           /* 0x1c */
};
#define OMCID_GEM_PAYLOAD_SIZE_MAX 4095u  /* DATA: 4.5.0 gal_ethernet_profile gn_gem_payload_size_max cap */

#define OMCID_IOC_GPE_CAPABILITY_GET      0x401c0461u
#define OMCID_IOC_GPE_OMCI_MT_ENABLE_SET  0x80040478u
#define OMCID_IOC_OPTIC_EVENT_SET         0x8004dc01u
#define OMCID_IOC_ONU_TEST_MODE_SET       0x8020010bu
#define OMCID_IOC_GPE_FWD_TABLES_CLEANUP  0x20000531u
#define OMCID_IOC_GPE_SCE_VERSION_GET     0xc008054fu
#define OMCID_IOC_ONU_LINE_ENABLE_GET     0x40040108u
#define OMCID_IOC_ONU_LINE_ENABLE_SET     0x80040107u
#define OMCID_IOC_GPE_LL_MODULES_ENABLE   0x80340445u
#define OMCID_IOC_GPE_EXC_QUEUE_CFG_SET   0x80140543u
#define OMCID_IOC_GPE_EGRESS_QUEUE_CFG_GET 0xc040040au
#define OMCID_IOC_GPE_EGRESS_QUEUE_CFG_SET 0x80400409u
#define OMCID_IOC_GPE_EGRESS_PORT_CFG_GET 0xc018042cu
#define OMCID_IOC_GPE_EGRESS_PORT_CFG_SET 0x8018042bu
#define OMCID_EVENT_MASK                  0x00346018u
#define OMCID_SCE_CONSTANTS_SIZE          176u
#define OMCID_IOC_OPTIC_EVENT_FIFO 0x4010dc00u

/* ================================================================================ ioctl ids (DATA) */
#define OMCID_IOC_GTC_CFG_SET           0x803a0301u
#define OMCID_IOC_GTC_CFG_GET           0x403a0302u
#define OMCID_IOC_GTC_STATUS_GET        0x402c0304u
#define OMCID_IOC_GTC_SERIAL_NUMBER_GET 0x40080314u
#define OMCID_IOC_GPE_TOD_SYNC_SET      0x80140426u
#define OMCID_IOC_GPE_TOD_SYNC_GET      0x40140428u
#define OMCID_IOC_ONU_SYNC_TIME_SET     0x80080109u
#define OMCID_IOC_PSM_CFG_SET           0x80280800u
#define OMCID_IOC_BOSA_RX_CFG_SET       0x8016cf00u
#define OMCID_IOC_BOSA_RX_CFG_GET       0x4016cf01u
#define OMCID_IOC_BOSA_TX_CFG_SET       0x8022cf02u
#define OMCID_IOC_BOSA_TX_CFG_GET       0x4022cf03u
#define OMCID_IOC_BOSA_RX_STATUS_GET    0x4020cf0cu
#define OMCID_IOC_BOSA_TX_STATUS_GET    0x4018cf0du
#define OMCID_IOC_MM_LASER_TEMPERATURE_GET 0x4002cb03u
#define OMCID_IOC_MM_DDMI_ELECTRICAL_VOLTAGE_GET 0x4004cb0au
#define OMCID_IOC_SFP_EEPROM_GET        0xc2845301u
#define OMCID_SFP_PAYLOAD               644u

#define OMCID_SZ_GTC_CFG     58u
#define OMCID_SZ_GTC_STATUS  44u
#define OMCID_SZ_GPE_CFG     32u
#define OMCID_SZ_TOD_SYNC    20u
#define OMCID_SZ_SYNC_TIME    8u   /* interval_enable@0 interval_supervision_ext@4 */
#define OMCID_SZ_PSM_CFG     40u   /* 10 words; word0 = mode (driver: 0/1/2/4 valid, drv_onu_gpe.c psm_cfg_set) */
#define OMCID_SZ_BOSA_RX_CFG 22u
#define OMCID_SZ_BOSA_TX_CFG 34u
#define OMCID_SZ_BOSA_RX_STATUS 32u
#define OMCID_SZ_BOSA_TX_STATUS 24u

/* ================================================================================ ioctl ids (DATA) ========== */
#define OMCID_IOC_GPE_STATUS_GET           0x40140403u /* GE nr 0x03, gpe_status 20 B */
#define OMCID_IOC_GPE_EQUEUE_CREATE        0x800c0407u
#define OMCID_IOC_GPE_EQUEUE_DELETE        0x80040408u /* GE nr 0x08, gpe_equeue 4 B */
#define OMCID_IOC_GPE_EQUEUE_CFG_SET       0x80400409u /* GE nr 0x09, gpe_equeue_cfg 64 B: issued only once per priority-queue create / update, after a CFG_GET of the same queue, as the vendor's daemon does */
#define OMCID_IOC_GPE_EQUEUE_CFG_GET       0xc040040au /* GE nr 0x0a, in 4 / out 64 */
#define OMCID_IOC_GPE_SCHED_CFG_SET        0x800c040eu /* GE nr 0x0e, gpe_scheduler_cfg 12 B */
#define OMCID_IOC_GPE_SCHED_CFG_GET        0xc00c040fu /* GE nr 0x0f, in 4 / out 12 */
#define OMCID_IOC_GPE_METER_CREATE         0x40040410u /* GE nr 0x10, gpe_meter 4 B out */
#define OMCID_IOC_GPE_METER_DELETE         0x80040411u /* GE nr 0x11, gpe_meter 4 B */
#define OMCID_IOC_GPE_METER_CFG_SET        0x801c0412u /* GE nr 0x12, gpe_meter_cfg 28 B */
#define OMCID_IOC_GPE_SCHED_CREATE         0x8024041fu /* GE nr 0x1f, gpe_sched_create 36 B */
#define OMCID_IOC_GPE_SCHED_DELETE         0x80040420u /* GE nr 0x20, gpe_scheduler_idx 4 B */
#define OMCID_IOC_GPE_TBS_CFG_SET          0x801c0422u /* GE nr 0x22, gpe_token_bucket_shaper_cfg 28 B */
#define OMCID_IOC_GPE_TBS_CREATE           0x80080446u /* GE nr 0x46, gpe_token_bucket_shaper 8 B */
#define OMCID_IOC_GPE_TBS_DELETE           0x80080447u /* GE nr 0x47, gpe_token_bucket_shaper 8 B */
#define OMCID_IOC_GPE_EQUEUE_GET           0xc00c044au /* GE nr 0x4a, in 4 / out gpe_equeue_create 12 */
#define OMCID_IOC_GPE_SCHED_GET            0xc024044bu /* GE nr 0x4b, in 4 / out gpe_sched_create 36 */
#define OMCID_IOC_GPE_EQUEUE_PATH_GET      0xc1380455u /* GE nr 0x55, in 4 / out gpe_equeue_path 312 */
#define OMCID_IOC_GPE_EGRESS_PORT_ENABLE   0x80040462u /* GE nr 0x62, gpe_epn 4 B */
#define OMCID_IOC_GPE_SCE_CONSTANTS_GET    0x40b00524u /* GE TABLE nr 0x24, gpe_sce_constants 176 B */
#define OMCID_IOC_GPE_SCE_CONSTANTS_SET    0x80b00525u /* GE TABLE nr 0x25, 176 B */
#define OMCID_IOC_GPE_ANI_EXC_CFG_SET      0x800c0545u /* GE TABLE nr 0x45, gpe_ani_exception_cfg 12 B */
#define OMCID_IOC_GPE_ANI_EXC_CFG_GET      0xc00c0546u /* GE TABLE nr 0x46, in 4 / out 12 */
#define OMCID_IOC_GPE_EXC_PROFILE_CFG_SET  0x800c0549u /* GE TABLE nr 0x49, gpe_exception_profile_cfg 12 B */
#define OMCID_IOC_GPE_EXC_PROFILE_CFG_GET  0xc00c054au /* GE TABLE nr 0x4a, in 4 / out 12 */

/* constants (DATA) */
#define OMCID_SCHED_INDEX_TCONT      93u
#define OMCID_SCHED_DS_TBS           67u
#define OMCID_SCHED_DS_TBS_ID        128u
#define OMCID_TBS_DS_INPUT           0x218u
#define OMCID_TBS_DRIVER_FIRST       64u
#define OMCID_TBS_DRIVER_LAST        66u
#define OMCID_UNI3_EGRESS_PORT       67u
#define OMCID_EQ_RESERVATION_THR     40u
#define OMCID_TD_RATE_MAX            312500000u /* CIR/PIR bound — 2.5 Gbit/s in bytes/s */
#define OMCID_TD_BURST_MAX           0x000fffffu/* CBS/PBS bound */
#define OMCID_TBS_CLEAN_RATE         312500000u /* shaper_clean cir/pir */
#define OMCID_TBS_CLEAN_BURST        16000000u  /* shaper_clean cbs/pbs */
#define OMCID_EXC_PROFILE_GEM        5u         /* the GEM ports' exception profile, both directions */
#define OMCID_EXC_IGMP_MLD           0x00800000u/* the mcc exception bit */
#define OMCID_API_NOT_AVAIL          (-3)       /* DATA: the `-3` the colour-marking / port-map helpers return */

/* ============================================================================= driver structs (DATA: DWARF) == */
struct gpe_equeue_create {     /* 12 B (also FIO_GPE_EGRESS_QUEUE_GET's output) */
	u32 index;
	u32 egress_port_number;
	u32 scheduler_input;
};
struct gpe_equeue_cfg {        /* 64 B */
	u32 index, enable, sbin_enable, weight, wred_enable, avg_weight, size, reservation_threshold;
	u32 drop_threshold_red, drop_threshold_green_max, drop_threshold_green_min;
	u32 drop_threshold_yellow_max, drop_threshold_yellow_min;
	u32 drop_probability_green, drop_probability_yellow, coloring_mode;
};
struct gpe_equeue_path_level { /* 32 B */
	u32 sbid, leaf, sie, sit, iwgt, qsid, soe, lvl;
};
struct gpe_equeue_path {       /* 312 B */
	u32 lvl, sbid, qe, epn, omid, epe;
	struct gpe_equeue_path_level info[9];
};
struct gpe_sched_create {      /* 36 B (also FIO_GPE_SCHEDULER_GET's output) */
	u32 index, use_tcont, level, scheduler_id, port_idx, connected_scheduler_index, use_regular;
	u32 scheduler_policy, priority_weight;
};
struct gpe_scheduler_cfg {     /* 12 B */
	u32 index, output_enable, weight;
};
struct gpe_meter_cfg {         /* 28 B */
	u32 index, cir, pir, cbs, pbs, color_aware, mode;
};
struct gpe_token_bucket_shaper_cfg { /* 28 B */
	u32 index, enable, mode, cir, pir, cbs, pbs;
};
struct gpe_token_bucket_shaper {     /* 8 B */
	u32 index, tbs_scheduler_block_input;
};
struct gpe_exception_profile_cfg {   /* 12 B */
	u32 exception_profile, ingress_exception_mask, egress_exception_mask;
};
struct gpe_ani_exception_cfg {       /* 12 B */
	u32 gem_port_index, ds_exception_profile, us_exception_profile;
};
#define OMCID_SCE_CONSTANTS_WORDS   44u  /* gpe_sce_constants, 176 B */
#define OMCID_SCE_LRN_FULL_FWD_WORD 25u
int  omci_api_full_fwd_set(struct omci_ctx *ctx, u32 sce[OMCID_SCE_CONSTANTS_WORDS]);   /* the constants as read: that word set right, all written */
void omci_api_full_fwd_follow(struct omci_ctx *ctx);                                     /* that word alone, when a change is complete */
void omci_api_bp_limits_gone(struct omci_ctx *ctx);                                      /* a MIB reset: no bridge port is left */
#define OMCID_SCE_ANI_PCP_EN_WORD   28u

/* ============================================================================================ ioctl ids (DATA) */
#define OMCID_IOC_GPE_EXT_VLAN_GET        0xc4140508u
#define OMCID_IOC_GPE_EXT_VLAN_SET        0x84120509u
#define OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET 0x80200514u
#define OMCID_IOC_GPE_EXT_VLAN_CUSTOM_GET 0x4020051au
#define OMCID_IOC_GPE_PARSER_CFG_SET      0x8014054bu
#define OMCID_IOC_GPE_PARSER_CFG_GET      0x4014054cu
#define OMCID_IOC_GPE_TAGGING_FILTER_CREATE 0xc118055bu /* GE nr 0x5b, IOWR 280 (out 4 = the new filter index) */
#define OMCID_IOC_GPE_TAGGING_FILTER_DELETE 0x8004055cu

#define OMCID_IOC_LAN_PORT_CFG_SET   0x80340703u
#define OMCID_IOC_LAN_PORT_CFG_GET   0xc0340704u
#define OMCID_IOC_LAN_PORT_ENABLE    0x80040705u
#define OMCID_IOC_LAN_PORT_DISABLE   0x80040706u
#define OMCID_IOC_LAN_LOOP_CFG_SET   0x80200707u
#define OMCID_IOC_LAN_LOOP_CFG_GET   0xc0200708u
#define OMCID_IOC_LAN_PORT_STATUS_GET 0xc0140709u
#define OMCID_IOC_LAN_PORT_CAP_SET   0x80240719u
#define OMCID_IOC_LAN_PORT_CAP_GET   0xc024071au
#define OMCID_IOC_LAN_802_1X_AUTH_SET 0x80080725u
#define OMCID_IOC_ONU_PORTMAP_GET    0x400c0111u

struct lan_port_cfg_751 {        /* 52 B */
	u32 index;
	u32 uni_port_en;
	s32 mdio_dev_addr;
	u32 gmux_mode;
	u32 mode;                    /* 0x10 enum lan_mode_interface: 0 OFF, 14 TBI_MAC, 15 TBI_PHY */
	u32 duplex_mode;             /* 0x14 enum lan_mode_duplex: 0 AUTO, 1 FULL, 2 HALF */
	u32 flow_control_mode;
	u32 speed_mode;              /* 0x1c enum lan_mode_speed: 0 AUTO 1 10 2 100 3 200 4 1000 5 2500 */
	u8  tx_clk_dly;
	u8  rx_clk_dly;
	u16 max_frame_size;          /* 0x22 */
	u32 lpi_enable;
	u32 autoneg_mode;            /* 0x28 */
	u32 invtx;
	u32 invrx;
};
struct lan_port_capability_cfg { /* 36 B */
	u32 index, full_duplex, half_duplex, mbit_10, mbit_100, mbit_1000, sym_pause, asym_pause, eee;
};
struct lan_loop_cfg {            /* 32 B */
	u32 index, mac_egress_loop_en, mii_ingress_loop_en, sgmii_ingress_loop_en, phy_ingress_loop_en,
	    phy_egress_loop_en, lan_port_ingress_loop_en, mac_swap_en;
};
struct lan_port_status {         /* 20 B */
	u32 index, mode, uni_port_en, link_status, phy_duplex;
};
struct lan_port_index { u32 index; };
/* struct lan_port_802_1x_auth_cfg {u32 lport; u32 state;} (8 B) and the dot1x update live in omcid_misc.h (one copy) */
struct onu_portmap { u8 cnt_lport; u8 map[11]; };           /* 12 B */

/* ================================================================================ ioctl ids (DATA) ========== */
#define OMCID_IOC_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY 0x801a0528u
#define OMCID_IOC_GPE_MAC_FILTER_ADD    0xc00a0540u
#define OMCID_IOC_GPE_MAC_FILTER_DELETE 0xc00a0541u
#define OMCID_IOC_GPE_TABLE_ENTRY_READ  0xc0540504u
#define OMCID_IOC_GPE_AGE_GET           0xc008051du
#define OMCID_IOC_LAN_PORT_802_1X_AUTH_CFG_SET 0x80080725u

/* ================================================================================ driver structs (DATA) ===== */
struct gpe_mac_mc_port_modify {
	u32 bridge_index;
	u32 port_map_index;
	u32 port_add;
	u32 fid;
	u32 igmp;
	u8  mc_mac[6];
	u8  pad_[2];          /* ours: alignment only, never passed (size 26) */
};
#define OMCID_SZ_MAC_MC_PORT_MODIFY 26u
struct gpe_mac_filter_io {
	u32 index;
	u8  mac[6];
	u8  pad_[2];          /* ours: alignment; the driver's 8-B reply fits in 12 */
};
#define OMCID_SZ_MAC_FILTER_IN 10u
/* LAN_PORT_802_1X_AUTH_CFG_SET in (8 B; our drv_onu_gpe.c lan_port_802_1x_auth_cfg_set: i[0] lport, i[1] state) */
struct lan_port_802_1x_auth_cfg {
	u32 lport;
	u32 state;
};

/* ============================================================================================ ioctl ids (DATA) */
#define OMCID_IOC_GPE_IPV4_MC_PORT_ADD       0x8014052cu
#define OMCID_IOC_GPE_IPV4_MC_PORT_DELETE    0x8014052du
#define OMCID_IOC_GPE_IPV4_MC_PORT_ACTIVITY  0xc014052fu
#define OMCID_IOC_GPE_IPV4_MC_FILTER_ADD     0x80c00530u
#define OMCID_IOC_GPE_IPV6_MC_PORT_ADD       0x80200536u
#define OMCID_IOC_GPE_IPV6_MC_PORT_DELETE    0x80200537u
#define OMCID_IOC_GPE_IPV6_MC_FILTER_ADD     0x80cc0539u
#define OMCID_IOC_GPE_IPV6_MC_PORT_ACTIVITY  0xc020053au
#define OMCID_IOC_GPE_VLAN_FID_ADD           0xc0040529u
#define OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_SET 0x80140543u
#define OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_GET 0xc0140544u
#define OMCID_IOC_GPE_METER_CFG_GET          0xc01c0413u

#define OMCID_IOC_LAN_LOOP_DETECTION_CFG_SET   0x800c0727u
#define OMCID_IOC_LAN_LOOP_DETECTION_PKT_SEND  0x80080729u

#define OMCID_IOC_GPE_LAN_EXC_CFG_SET 0x80100547u
#define OMCID_IOC_GPE_LAN_EXC_CFG_GET 0xc0100548u
struct gpe_lan_exception_cfg_751 {   /* 16 B (7.5.1) */
	u32 lan_port_index;
	u32 exception_profile;
	u32 uni_except_meter_id;
	u32 uni_except_meter_enable;
};

/* the LCT port's constants (DATA) */
#define OMCID_LCT_EXC_PROFILE   1u
#define OMCID_LCT_EXC_MASK      0x10488000u  /* the ingress exception bits set while unlocked */
#define OMCID_LCT_METER_RATE    0x007a1200u  /* cir = pir (8,000,000 bytes/s) */
#define OMCID_LCT_METER_BURST   0x0003a980u  /* cbs = pbs (240,000 bytes) */
#define OMCID_LCT_METER_MODE    2u

#define OMCID_IOC_GTC_SN_SET   0x80080313u   /* gtc_func_tbl nr 19 gtc_serial_number_set, 8 B in (7.5.1 abi; config_onu.c) */
#define OMCID_IOC_GTC_SN_GET   0x40080314u   /* nr 20 gtc_serial_number_get, 8 B out */
#define OMCID_IOC_GTC_PW_SET   0x800a0315u   /* nr 21 gtc_password_set, 10 B in */
#define OMCID_IOC_GTC_PW_GET   0x400a0316u   /* nr 22 gtc_password_get, 10 B out */
#define OMCID_IOC_PLOAM_STATE_GET 0x400c0604u   /* {curr, previous, elapsed_ms}, 12 B (gpon/gpon.h GPON_FIO_PLOAM_STATE_GET) */

/* ============================================================================================ the ioctls (DATA) */
/* LAN magic 7 */
#define PM_IOC_LAN_COUNTER_GET        0xc180070au
#define PM_IOC_LAN_COUNTER_RESET      0x8010070bu
#define PM_IOC_LAN_THRESHOLD_SET      0x8174070cu
#define PM_IOC_LAN_THRESHOLD_GET      0xc174070du
#define PM_IOC_LAN_TOTAL_COUNTER_GET  0xc1740724u
/* GPE magic 4 */
#define PM_IOC_BRIDGE_COUNTER_GET     0xc0140416u
#define PM_IOC_BRIDGE_THRESHOLD_SET   0x800c0417u
#define PM_IOC_BRIDGE_THRESHOLD_GET   0xc00c0418u
#define PM_IOC_TMU_COUNTER_GET        0xc0180421u
#define PM_IOC_GEM_COUNTER_GET        0xc02c042fu
#define PM_IOC_GEM_THRESHOLD_SET      0x80240430u
#define PM_IOC_GEM_THRESHOLD_GET      0xc0240431u
#define PM_IOC_GEM_COUNTER_RESET      0x800c0433u
#define PM_IOC_BP_COUNTER_GET         0xc0340465u
#define PM_IOC_SCE_COUNTER_GET        0xc00c046au
#define PM_IOC_GEM_TOTAL_COUNTER_GET  0xc024046du
#define PM_IOC_BP_TOTAL_COUNTER_GET   0xc02c046fu /* nr 0x6f IOWR 44 */
#define PM_IOC_TR181_COUNTER_GET      0xc800045fu /* nr 0x5f IOWR 2048 */
/* GTC magic 3 */
#define PM_IOC_GTC_STATUS_GET         0x402c0304u
#define PM_IOC_GTC_COUNTER_GET        0xc0b0030eu
#define PM_IOC_GTC_THRESHOLD_SET      0x80a8030fu
#define PM_IOC_GTC_THRESHOLD_GET      0x40a80310u
#define PM_IOC_GTC_COUNTER_RESET      0x80080312u
#define PM_IOC_GTC_TOTAL_COUNTER_GET  0x40a8031fu /* nr 0x1f IOR 168: gtc_cnt_value since the start; never cleared by a read */
/* PSM magic 8 (drv_onu_psm.c) */
#define PM_IOC_PSM_COUNTER_GET        0xc020080cu
/* ONU magic 1 */
#define PM_IOC_ONU_SYNC_TIME_SET      0x80080109u

/* ================================================================== driver struct word layouts (DATA: OUR DWARF) */
/* union lan_counter_get_u (384 B = 96 words): in = lan_cnt_interval {index@w0, reset_mask u64 @w1, curr@w3}; out =
 * lan_counters {interval (16 B), val@w4}. lan_cnt_val: rx ictrll_counter @+0x00, sce sce_lan_counter @+0x70, tx
 * octrll_counter @+0xa8, mac mac_counter @+0xf0, tx_drop_events @+0x168. */
#define PM_LAN_GET_WORDS   96u
#define PM_LAN_THR_WORDS   93u   /* lan_cnt_threshold {index, lan_cnt_val} = 372 B; the val starts at w1 */
#define PM_LAN_VAL_RX         0x000u
#define PM_LAN_VAL_SCE        0x070u
#define PM_LAN_VAL_TX         0x0a8u
#define PM_LAN_VAL_MAC        0x0f0u
#define PM_LAN_VAL_TX_DROP    0x168u
/* byte offsets of the u64 fields inside lan_cnt_val */
#define LAN_RX_FRAMES      (PM_LAN_VAL_RX + 0x00u)
#define LAN_RX_BYTES       (PM_LAN_VAL_RX + 0x08u)
#define LAN_RX_UNDERSIZED  (PM_LAN_VAL_RX + 0x10u)
#define LAN_RX_OVERSIZED   (PM_LAN_VAL_RX + 0x18u)
#define LAN_RX64           (PM_LAN_VAL_RX + 0x20u)   /* rx64, rx65, rx128, rx256, rx512, rx1024: +8 each */
#define LAN_RX_BUF_OVF     (PM_LAN_VAL_RX + 0x58u)
#define LAN_RX_MAC_ERROR   (PM_LAN_VAL_RX + 0x68u)
#define LAN_SCE_RX_BC      (PM_LAN_VAL_SCE + 0x00u)
#define LAN_SCE_RX_MC      (PM_LAN_VAL_SCE + 0x08u)
#define LAN_SCE_NON_PPPOE  (PM_LAN_VAL_SCE + 0x18u)
#define LAN_SCE_TX_MC      (PM_LAN_VAL_SCE + 0x20u)
#define LAN_SCE_TX_BC      (PM_LAN_VAL_SCE + 0x28u)
#define LAN_TX_FRAMES      (PM_LAN_VAL_TX + 0x00u)
#define LAN_TX_BYTES       (PM_LAN_VAL_TX + 0x08u)
#define LAN_TX64           (PM_LAN_VAL_TX + 0x10u)   /* tx64..tx1024 +8 each, tx1519 @+0x40 */
#define LAN_TX1519         (PM_LAN_VAL_TX + 0x40u)
#define LAN_MAC_FCS        (PM_LAN_VAL_MAC + 0x00u)
#define LAN_MAC_ALGN       (PM_LAN_VAL_MAC + 0x08u)
#define LAN_MAC_RX_FRAG    (PM_LAN_VAL_MAC + 0x10u)
#define LAN_MAC_TX_BUF_OVF (PM_LAN_VAL_MAC + 0x28u)
#define LAN_MAC_TX_MAC_ERR (PM_LAN_VAL_MAC + 0x30u)
#define LAN_MAC_EXC_COL    (PM_LAN_VAL_MAC + 0x40u)
#define LAN_MAC_LATE_COL   (PM_LAN_VAL_MAC + 0x48u)
#define LAN_MAC_SGL_COL    (PM_LAN_VAL_MAC + 0x50u)
#define LAN_MAC_MUL_COL    (PM_LAN_VAL_MAC + 0x58u)
#define LAN_MAC_DEF_TRANS  (PM_LAN_VAL_MAC + 0x60u)
#define LAN_MAC_CARRIER    (PM_LAN_VAL_MAC + 0x68u)
#define LAN_MAC_SQE        (PM_LAN_VAL_MAC + 0x70u)
#define LAN_TX_DROP        PM_LAN_VAL_TX_DROP
/* gtc_cnt_value (168 B) u64 offsets; gtc_counters = {gtc_cnt_interval {reset_mask, curr} (8 B), val} (176 B) */
#define GTC_FEC_ERROR_CORR    0x28u
#define GTC_FEC_WORDS_CORR    0x30u
#define GTC_FEC_WORDS_UNCORR  0x38u
#define GTC_FEC_WORDS_TOTAL   0x40u
#define GTC_FEC_SECONDS       0x48u
#define GTC_TX_FRAMES         0x50u   /* the PDUs sent, the OMCI channel's among them: the packet engine counts whole ones */
#define GTC_RX_GEM_DROPPED    0x78u
#define GTC_DROP              0x88u
#define GTC_RX_OVERSIZED      0x90u   /* longer than the packet engine is set to take (gpe_cfg pdu_size_max_eth): thrown away */
/* gpe_tr181_counters (48 B): bytes sent / received, packets sent / received (u64 each), then six u32 */
#define TR181_WORDS           512u
#define TR181_RX_PACKETS      0x18u
/* gpe_cnt_gem_val (32 B): rx {frames, bytes}, tx {frames, bytes} */
#define GEM_RX_FRAMES 0x00u
#define GEM_RX_BYTES  0x08u
#define GEM_TX_FRAMES 0x10u
#define GEM_TX_BYTES  0x18u
/* gpe_cnt_bridge_port_val (40 B) */
#define BPC_LEARNING_DISCARD 0x00u
#define BPC_IBP_GOOD         0x08u
#define BPC_IBP_DISCARD      0x10u
#define BPC_EBP_GOOD         0x18u

/* the optic driver's states the start waits through (omcid_laser.c) */
#define OMCID_OPTIC_CONFIG 2
#define OMCID_OPTIC_TABLE_CALC 4
#define OMCID_OPTIC_CALIBRATE 8
#define OMCID_OPTIC_RUN 9

/* the command line's: a firmware image's window into the driver's download buffer, the driver's version */
#define OMCID_IOC_GPE_OMCI_WINDOW_SET 0x9f040477u
#define OMCID_IOC_ONU_VERSION_GET 0x41e00104u

/* ---- the ext-VLAN entries (omcid_api_vlan.c), for this directory: the core names a table by its key (omcid_vlan.h omci_api_vlan_*) ---- */
int omci_api_ext_vlan_idx_get(struct omci_ctx *ctx, u32 key, u8 ds, u32 *idx);
int omci_api_ext_vlan_delete(struct omci_ctx *ctx, u32 idx);
int omci_api_ext_vlan_rule_clear(struct omci_ctx *ctx, u8 ds, u32 idx);
int omci_api_ext_vlan_rule_delete(struct omci_ctx *ctx, u32 key, u8 ds, u32 rule);
int omci_api_lan_port_ext_vlan_set(struct omci_ctx *ctx, u32 lan, u8 egress_en, u8 egress_idx, u8 ingress_en,
				   u8 ingress_idx, u8 incremental);
int omci_api_us_gem_ext_vlan_set(struct omci_ctx *ctx, u32 gpix, u8 en, u8 idx, u8 incremental);
int omci_api_ds_gem_ext_vlan_set(struct omci_ctx *ctx, u32 gpix, u8 en, u8 idx);
u8   omci_api_dscp_profile_create(struct omci_ctx *ctx, const u8 map[24]);
void omci_api_dscp_profile_delete(struct omci_ctx *ctx, u8 profile);
int  omci_api_dscp_profile_add(struct omci_ctx *ctx, u8 profile);
int omci_api_ext_vlan_idx_release(struct omci_ctx *ctx, u32 key, u8 ds, u32 *idx);
/*... its read-only look-up: the index mapped for (key, dir), nothing created; OMCI_API_NOT_FOUND = none */
int omci_api_ext_vlan_idx_lookup(u32 key, u8 ds, u32 *idx);

#endif /* OMCID_FALCON_H */
