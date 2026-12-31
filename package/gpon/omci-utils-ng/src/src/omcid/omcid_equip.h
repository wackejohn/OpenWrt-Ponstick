/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_EQUIP_H
#define OMCID_EQUIP_H

#include "omcid.h"
#include "base/base.h"

#define OMCID_MT_TEST          18u
#define OMCID_MT_TEST_RESULT   27u
#define OMCID_TEST_SELF        7u

/* ================================================================================ explicit big-endian accessors */

#define OMCID_ENV_ABSENT (-16)
#define OMCID_OLT_TYPE_PATH "/etc/omci-ng/olt_type"
struct omcid_equip_hooks {
	void *user;
	/* plat_eeprom_get. NULL = no EEPROM in this build: the init keeps its template value */
	int (*eeprom_get)(void *user, u32 page, u16 at, u8 *buf, u16 len);
	int (*env_get)(void *user, const char *name, char *buf, u32 cap);
	int (*estop_set)(void *user, u8 state);
	int (*olt_type_get)(void *user, char *buf, u32 cap);
	int (*olt_type_set)(void *user, const char *value);
	u64 (*clock_us)(void *user);
	int (*test_defer)(void *user, u32 delay_ms, u16 class_id, u16 instance, u16 tci, u8 dev_id);
	int (*reboot)(void *user, u32 delay_ms);
	int (*uni_lock)(struct omci_ctx *ctx, u16 uni_me_id);
};
void omcid_equip_hooks_set(const struct omcid_equip_hooks *h);   /* copied; NULL clears every hook. A clock_us hook
                                                                  * read here is the SysUpTime origin. */
bool omcid_equip_uptime_us(u64 *us);   /* false: no clock hook */
/* ONU2-G SysUpTime, in 10 ms: since the hooks were set, or since the last re-registration that stood for a restart the OLT asked
 * for (its Reboot, its Activate: omcid_equip_restarted). The clock above, which omcid's own records use, never moves back */
void omcid_equip_restarted(void);
u32  omcid_equip_sysuptime(void);
const struct omcid_equip_hooks *omcid_equip_hooks_get(void);
struct omcid_olt_id;
void omcid_equip_olt_type(const struct omcid_olt_id *id, bool vendor_in_write);

#define OMCID_OMCC_DEFAULT 0xA0u
u8   omcid_omcc_version_of(u32 v);   /* what omcid_omcc_version_set stores for v, nothing stored */
void omcid_omcc_version_set(u8 v);
bool omcid_omcc_known(u32 v);        /* v is one of the versions above (else omcid reports 0x82) */
u8   omcid_omcc_version(void);
u8   omcid_omcc_presented_of(int cell, u8 run);
u8   omcid_omcc_presented(void);   /* the live one: the applied identity's cell, else the version run now */
u32  omcid_omcc_bit(void);           /* the one-hot bit */
bool omcid_omcc_supports(u32 mask);
u8   omcid_onu_g_traff_mgmt_latched(void);
#define OMCID_PQ_SCALE_OWN 48u
#define OMCID_ONUG_LOGICAL_DEFAULT true   /* the daemon's start value AND omcid_equip_config_reset()'s */
void omcid_onu_g_logical_set(bool on);
bool omcid_onu_g_logical_any_omcc(void);
/* gpon.onu.power_saving in force (omcid_me_equip.c, the one rule of ME 336's update): false = never (the default — the OLT's
 * mode stored and read back, the driver handed mode 0), true = olt (the OLT's mode handed to the driver). The daemon calls
 * omcid_power_saving_apply whenever a configuration comes into force: on a change of the value it tells the driver at once
 * (never: mode 0; olt: the mode an OLT's Set stored, if any), the stored ME 336 values unchanged. omcid_power_saving_set only
 * sets the value (tests); omcid_equip_config_reset() puts back never */
void omcid_power_saving_apply(struct omci_ctx *ctx, struct mib *mib, bool follow_olt);
void omcid_power_saving_set(bool follow_olt);
bool omcid_power_saving_olt(void);
/* the owner's read-out of ONU-G (omcid_cli.c me_read: meg / meadg / me.get / mib.dump): attributes 10 / 11 as the OLT's Get
 * answers them below OMCC 0xA1 (the configured pair, else the env — read now, never stored), so the read-out the validity
 * rule opens (omcid_attr_valid) shows the OLT's value, not the ME's zeros. A no-op for another class. */
void omcid_onu_g_logical_readout(const struct me *me, u8 *data);
void omcid_equip_state_reset(void);
/* the configuration back to defaults: hooks cleared, OMCC version 0xA0 (tests; the daemon configures once) */
void omcid_equip_config_reset(void);
u16  omcid_equip_api_gem_blk_override(void);
void omcid_equip_api_reset(void);           /* api state + hooks */

/* ================================================================================ omcid_api_equip.c — the omci_api layer
 * Return 0 or <0 (an ioctl's -errno, or OMCI_API_ERROR). me_id = the OMCI instance. */
int omci_api_onu2_g_update(struct omci_ctx *ctx, u16 me_id, u8 security_mode, u8 cur_conn_mode,
			   u16 prio_queue_scale);
int omci_api_onu2_g_destroy(struct omci_ctx *ctx, u16 me_id);

/* the pure conversions (exported for the test; DATA formulas in omcid_api_equip.c) */
u16 omcid_conv_rx_power(u32 meas_power_1490_rssi, s16 offset_db);
u16 omcid_conv_tx_power(u16 slope, u16 bias, u16 mod, u16 laser_thr, s16 offset_db);
u32 omcid_conv_rx_threshold(u8 x, bool upper);                           /* 255 = default */
u16 omcid_conv_tx_threshold(u8 x, u16 slope, bool upper);                /* 129 = default */
u16 omcid_conv_temperature(u16 kelvin);
u16 omcid_conv_voltage(u32 v);
u16 omcid_conv_bias(u16 bias);

/* ================================================================================ omcid_me_equip.c */
/* ONU-G (256) / ONU2-G (257) hooks — wired into omcid_me_base.c's tables */
void omcid_onu_g_init(struct mib *mib, struct me *me);
/* what an ONU-G (which 0: vendor id, 4 B) / ONU2-G (which 1: equipment id, 20 B) init would present NOW — the
 * same EEPROM read and default as at a MIB build (the reload's drift check: config_onu rewrote the field); false = no
 * EEPROM hook (the unit test) */
bool omcid_equip_id_now(u32 which, u8 *out);
enum omci_result omcid_onu_g_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask);
enum omci_result omcid_onu_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me);
enum omci_result omcid_onu_g_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_onu_g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_onu_g_test(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_onu_g_sync_time(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				       const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_reboot(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp);
void omcid_onu2_g_init(struct mib *mib, struct me *me);
void omcid_onu2_g_shutdown(struct mib *mib, struct me *me);
enum omci_result omcid_onu2_g_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask);
enum omci_result omcid_onu2_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me);
enum omci_result omcid_onu2_g_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_onu2_g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp);

enum omci_result omcid_equip_volatile_read(struct omci_ctx *ctx, const struct me *me, u8 *data, u16 mask, bool upload);

int omcid_equip_test_result(struct omci_ctx *ctx, u16 class_id, u16 instance, u16 tci, u8 dev_id, u8 *buf, u32 cap);

/* ---- self-description (287/288/289): decoded, table contents built, NOT registered (see omcid_me_equip.c) ---- */
u32 omcid_selfdesc_me_type_table(struct mib *mib, u8 *buf, u32 cap);
u32 omcid_selfdesc_msg_type_table(u8 *buf, u32 cap);

#endif /* OMCID_EQUIP_H */
