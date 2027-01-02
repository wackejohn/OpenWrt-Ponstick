/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * plat_saturn.c — Cortina Access Saturn (CA8271S) platform backend for Peter-Pon r711 omcid.
 *
 * Implements src/omcid/omcid_plat.h and plat/plan/plat_plan.h on top of
 * lib/gpon/pon_hal.h + lib/gpon/backend_saturn.c (native Linux 6.18
 * /dev/saturn_omci + /sys/class/saturn-pon/pon0, legacy ca-sdk fallback,
 * SFF-8472 /dev/i2c-0 DDM for ANI-G ME 263 optical power, and ME 332 MSK).
 */
#include "omcid_plat.h"
#include "plat/plan/plat_plan.h"
#include "omcid_place.h"
#include "omcid_sec.h"
#include "omcid_uni.h"
#include "gpon/pon_hal.h"
#include "kit/wire.h"
#include "mono/mono.h"
#include "slog/slog.h"
#include "str/str.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

/* Linked when built via plat/plat.mk (`make kit PLAT=saturn`); weak fallback for target OpenWrt build. */
__attribute__((weak)) int kit_fibre(void) { return -1; }

/* Platform IP Host (ME 134 / 347) management netdev & MAC fallback hooks (omcid_uni.h). */
const char *omcid_plat_mgmt_ifname(void) { return PON_HAL_MGMT_IFNAME; }
const char *omcid_plat_mgmt_device(void) { return PON_HAL_MGMT_IFNAME; }
int omcid_plat_mgmt_mac(u8 mac[6]) { return pon_hal_iphost_mac(mac); }
bool omcid_plat_fast_start(void) { return pon_hal_is_saturn(); }

/* backend_saturn.c uses host-endian memcpy (sat_get_u32/sat_set_u32) on little-endian Saturn MIPS32el & host. */
static inline void sat_put_u32(u8 *p, u32 v) { memcpy(p, &v, sizeof v); }
static inline u32  sat_take_u32(const u8 *p) { u32 v; memcpy(&v, p, sizeof v); return v; }

/* ---- Pure-integer optical power conversion: nW -> G.988 0.002 dBm / 0.002 dBuW ----
 * 0.002 dBm = 500 * 10 * log10(nw / 1e6) = 1505.1499783199 * log2(nw) - 30000.
 * 0.002 dBuW = 0.002 dBm + 15000 (0 dBuW = -30 dBm).
 * 16 fractional bits of log2(nw) gives < 0.0001 dB error with zero floating-point / libm. */
static u16 nw_to_g988_db(u32 nw, bool uw_ref)
{
	u32 msb = 0, tmp, q;
	u64 log2_q16;
	s64 steps;

	if (nw == 0u)
		return 0x8000u;
	tmp = nw;
	while (tmp > 1u) {
		tmp >>= 1;
		msb++;
	}
	if (msb >= 16u)
		q = nw >> (msb - 16u);
	else
		q = nw << (16u - msb);
	log2_q16 = (u64)msb << 16;
	for (int i = 15; i >= 0; i--) {
		u64 sq = ((u64)q * (u64)q) >> 16;
		if (sq >= (2ull << 16)) {
			log2_q16 |= (1ull << i);
			q = (u32)(sq >> 1);
		} else {
			q = (u32)sq;
		}
	}
	steps = (s64)((log2_q16 * 98641509ull + (1ull << 31)) >> 32) - (uw_ref ? 15000 : 30000);
	if (steps < -32767)
		steps = -32767;
	if (steps > 32767)
		steps = 32767;
	return (u16)(s16)steps;
}

/* ---- Platform state ---- */
#define SAT_TCONTS_MAX 15u
#define SAT_QUEUES_MAX 128u
#define SAT_GEMS_MAX   128u
#define SAT_EVQ_MAX    8u

struct sat_tcont_map {
	bool used;
	plat_key key;
	u16 alloc_id;
};

struct sat_queue_map {
	bool used;
	plat_key key;
	plat_key tcont;
};

struct sat_gem_map {
	bool used;
	plat_key key;
	u16 id;
	u16 alloc_id;
	u32 slot;
};

struct plat {
	struct plat_caps caps;
	int omci_fd;
	bool is_pkt_sock;
	bool using_kit;
	bool line_on;
	u8 rx_buf[2048];
	struct plat_signin signin;
	bool link_known;
	struct plat_link link;
	u64 last_poll_ms;
	u64 quarter_epoch_ms;
	struct plat_event evq[SAT_EVQ_MAX];
	u32 evq_head, evq_tail;
	struct sat_tcont_map tconts[SAT_TCONTS_MAX];
	struct sat_queue_map queues[SAT_QUEUES_MAX];
	struct sat_gem_map gems[SAT_GEMS_MAX];
	struct pon_hal_svc_rule last_rules[32];
	u32 last_nr;
	bool rules_synced;
};

static struct plat g_sat;
static void saturn_sync_forwarding(struct plat *p);

static void evq_push(struct plat *p, const struct plat_event *e)
{
	u32 next = (p->evq_tail + 1u) % SAT_EVQ_MAX;
	if (next == p->evq_head)
		return;
	p->evq[p->evq_tail] = *e;
	p->evq_tail = next;
}

/* ---- ME 332 G.9807.1 OMCI_IK transition hook ---- */
static void saturn_sec_msk_commit(struct omci_ctx *ctx, const u8 msk[16], const u8 sn[8])
{
	int rc;

	(void)ctx;
	(void)sn;
	if (!pon_hal_is_active())
		return;
	rc = pon_hal_omci_ik_set_msk(msk);
	if (rc != 0)
		slog(LOG_WARNING, "[omcid] ME 332: saturn omci_msk update failed (%d)", rc);
	else
		slog(LOG_INFO, "[omcid] ME 332: updated Saturn hardware OMCI_IK from MSK");
}

/* ---- before the chip is opened ---- */
int plat_line_held(void) { return PLAT_CANNOT; }
void plat_last_gasp_set(bool announce) { (void)announce; }

enum plat_cycle plat_line_cycle(void)
{
	return PLAT_CYCLE_WAS_OFF;
}

/* ---- the chip ---- */
int plat_open(struct plat **out, struct omci_ctx *ctx)
{
	struct plat *p = &g_sat;
	u8 mode;

	(void)ctx;
	memset(p, 0, sizeof *p);
	p->omci_fd = -1;

	mode = pon_hal_is_active() ? pon_hal_pon_mode_get() : PON_HAL_MODE_XGSPON;
	p->caps = (struct plat_caps){
		.pon = mode == PON_HAL_MODE_GPON ? PLAT_PON_GPON :
		       mode == PON_HAL_MODE_XGPON ? PLAT_PON_XGPON : PLAT_PON_XGSPON,
		.bridges = 8,
		.bridge_ports = 88,
		.mappers = 32,
		.vlan_rules = 64,
		.tconts = SAT_TCONTS_MAX,
		.queues_up = 8,
		.router_ports = 1,
		.queues_down = 8,
		.gem_ports = 64,
		.queue_bytes_up = 1280u * 512u,
		.queue_bytes_down = 512u * 512u,
		.reading_fails_get = false,
		.id_at_boot = true,
	};

	if (pon_hal_is_active()) {
		p->omci_fd = pon_hal_omci_sock_open(&p->is_pkt_sock);
		omcid_sec_msk_hook_set(saturn_sec_msk_commit);
	}
	if (p->omci_fd < 0) {
		p->omci_fd = kit_fibre();
		if (p->omci_fd >= 0)
			p->using_kit = true;
	}
	if (p->omci_fd < 0 && !p->using_kit) {
		if (!pon_hal_is_active())
			p->using_kit = true;
		else
			return PLAT_FAILED;
	}

	p->quarter_epoch_ms = mono_ms();
	*out = p;
	return PLAT_OK;
}

void plat_close(struct plat *p)
{
	if (!p)
		return;
	if (p->omci_fd >= 0) {
		close(p->omci_fd);
		p->omci_fd = -1;
	}
}

const struct plat_caps *plat_caps(const struct plat *p) { return &p->caps; }

int plat_begin(struct plat *p, bool *stopped)
{
	(void)p;
	*stopped = false;
	return PLAT_OK;
}

int plat_start(struct plat *p, struct plat_started *s)
{
	u64 t0 = mono_ms();

	memset(s, 0, sizeof *s);
	if (p->line_on)
		return PLAT_OK;

	s->from_ms = t0;
	if (!p->using_kit) {
		u8 w[4];
		sat_put_u32(w, 1u);
		(void)pon_hal_omcid_ioctl(false, 0x80040107u, w, sizeof w);
	}
	s->light_ms = s->line_ms = mono_ms();
	s->line_on = p->line_on = true;
	if (p->signin.state == 0u)
		p->signin = (struct plat_signin){ .state = 1u, .before = 0u };
	return PLAT_OK;
}

/* ---- OMCI channel & events ---- */
u32 plat_fds(const struct plat *p, int fds[PLAT_FDS_MAX])
{
	if (p->omci_fd < 0)
		return 0u;
	fds[0] = p->omci_fd;
	return 1u;
}

int plat_event(struct plat *p, int fd, struct plat_event *e)
{
	e->ev = PLAT_EV_NONE;

	if (fd < 0) {
		if (p->evq_head != p->evq_tail) {
			*e = p->evq[p->evq_head];
			p->evq_head = (p->evq_head + 1u) % SAT_EVQ_MAX;
			return 1;
		}
		return 0;
	}
	if (fd != p->omci_fd)
		return 0;

	if (p->using_kit) {
		ssize_t n = read(p->omci_fd, p->rx_buf, sizeof p->rx_buf);
		if (n <= 0)
			return (n == 0 || errno == EAGAIN || errno == EINTR) ? 0 : PLAT_FAILED;
		e->ev = PLAT_EV_OMCI;
		e->u.omci.msg = p->rx_buf;
		e->u.omci.len = (u32)n;
		return 1;
	}

	u32 out_len = 0u;
	int got = pon_hal_omci_recv(p->omci_fd, p->is_pkt_sock, p->rx_buf, (u32)sizeof p->rx_buf, &out_len);
	if (got < 0)
		return PLAT_FAILED;
	if (got == 0 || out_len == 0u)
		return 0;
	e->ev = PLAT_EV_OMCI;
	e->u.omci.msg = p->rx_buf;
	e->u.omci.len = out_len;
	return 1;
}

u64 plat_tick(struct plat *p, u64 now_ms)
{
	if (p->using_kit)
		return 0u;
	if (p->last_poll_ms != 0u && now_ms - p->last_poll_ms < 500u)
		return p->last_poll_ms + 500u;
	p->last_poll_ms = now_ms;

	u32 cur = 0u;
	if (pon_hal_ploam_state_get(&cur, NULL, NULL) == 0 && cur != p->signin.state) {
		struct plat_event ev = { .ev = PLAT_EV_SIGNIN };
		p->signin = (struct plat_signin){ .state = cur, .before = p->signin.state };
		ev.u.signin = p->signin;
		evq_push(p, &ev);
	}

	bool up = false;
	u32 mbps = 0u;
	if (pon_hal_lan_status(&up, &mbps) == 0) {
		if (!p->link_known || p->link.up != up || p->link.mbps != mbps) {
			struct plat_event ev = { .ev = PLAT_EV_LINK };
			p->link_known = true;
			p->link = (struct plat_link){ .up = up, .half = false, .mbps = mbps };
			ev.u.link.port = 0u;
			ev.u.link.l = p->link;
			evq_push(p, &ev);
		}
	}

	saturn_sync_forwarding(p);

	if (now_ms - p->quarter_epoch_ms >= 900000ull) {
		struct plat_event ev = { .ev = PLAT_EV_QUARTER };
		p->quarter_epoch_ms = now_ms;
		evq_push(p, &ev);
	}

	return now_ms + 500u;
}

int plat_omci_send(struct plat *p, const u8 *msg, u32 len)
{
	if (p->omci_fd < 0)
		return PLAT_CANNOT;
	if (p->using_kit)
		return write(p->omci_fd, msg, len) == (ssize_t)len ? PLAT_OK : PLAT_FAILED;
	return pon_hal_omci_send(p->omci_fd, p->is_pkt_sock, msg, len) == 0 ? PLAT_OK : PLAT_FAILED;
}

int  plat_frame_want(struct plat *p, u32 kinds, bool on)
{
	(void)on;
	/* Saturn forwards IGMP/MLD in the hardware/bridge data path rather than CPU-trapping joins;
	 * report PLAT_OK on live hardware so plan_joins() does not falsely mark multicast chip_cannot. */
	if (p && !p->using_kit && kinds == (1u << PLAT_FR_JOIN))
		return PLAT_OK;
	return PLAT_CANNOT;
}
int  plat_frame_pass(struct plat *p) { (void)p; return PLAT_CANNOT; }
int  plat_sections_keep(struct plat *p, bool keep) { (void)p; (void)keep; return PLAT_CANNOT; }
long plat_sections_read(struct plat *p, u8 *window, u32 cap) { (void)p; (void)window; (void)cap; return PLAT_CANNOT; }
int  plat_sections_put(struct plat *p, const u8 *window, u32 len) { (void)p; (void)window; (void)len; return PLAT_CANNOT; }

/* ---- sign-in and identity ---- */
int plat_id_set(struct plat *p, u32 which, const struct plat_id *id)
{
	if (p->using_kit)
		return PLAT_OK;
	if (which & PLAT_ID_SERIAL) {
		u8 sn[8];
		memcpy(sn, id->serial, 8u);
		(void)pon_hal_omcid_ioctl(false, 0x80080313u, sn, 8u);
	}
	if (which & PLAT_ID_PASSWORD) {
		u8 reg[36];
		memcpy(reg, id->registration, 36u);
		(void)pon_hal_omcid_ioctl(false, 0x80240315u, reg, 36u);
	}
	return PLAT_OK;
}

int plat_id_get(struct plat *p, u32 which, struct plat_id *id)
{
	memset(id, 0, sizeof *id);
	if (p->using_kit)
		return PLAT_OK;
	if (which & PLAT_ID_SERIAL)
		(void)pon_hal_omcid_ioctl(false, 0x40080314u, id->serial, 8u);
	if (which & PLAT_ID_PASSWORD) {
		pon_hal_cred_get(NULL, id->registration);
		memcpy(id->password, id->registration, 10u);
	}
	return PLAT_OK;
}

int plat_eeprom_get(struct plat *p, u32 page, u16 at, u8 *buf, u16 len)
{
	if (p->using_kit || page > 1u)
		return PLAT_CANNOT;
	return pon_hal_sfp_eeprom_read((int)page, at, buf, len) == 0 ? PLAT_OK : PLAT_FAILED;
}

int plat_line_set(struct plat *p, bool on)
{
	if (!p->using_kit) {
		u8 w[4];
		sat_put_u32(w, on ? 1u : 0u);
		if (pon_hal_omcid_ioctl(false, 0x80040107u, w, sizeof w) != 0)
			return PLAT_FAILED;
	}
	p->line_on = on;
	return PLAT_OK;
}

int plat_line_get(struct plat *p, bool *on)
{
	if (p->using_kit) {
		*on = p->line_on;
		return PLAT_OK;
	}
	u8 w[4] = { 0 };
	if (pon_hal_omcid_ioctl(false, 0x40040108u, w, sizeof w) != 0)
		return PLAT_FAILED;
	*on = sat_take_u32(w) != 0u;
	return PLAT_OK;
}

int plat_signin_get(struct plat *p, struct plat_signin *s)
{
	if (p->using_kit) {
		*s = p->signin;
		return PLAT_OK;
	}
	u32 cur = 0u, prev = 0u;
	if (pon_hal_ploam_state_get(&cur, &prev, NULL) != 0)
		return PLAT_FAILED;
	s->state = cur;
	s->before = prev;
	return PLAT_OK;
}

int plat_ranging_get(struct plat *p, struct plat_ranging *r)
{
	struct pon_hal_gtc_status gs;

	memset(r, 0, sizeof *r);
	if (p->using_kit)
		return PLAT_OK;
	if (pon_hal_gtc_status_get(&gs) != 0)
		return PLAT_FAILED;
	r->onu_id = gs.onu_id;
	r->response_ns = (u16)(gs.response_time > 0xffffu ? 0xffffu : gs.response_time);
	return PLAT_OK;
}

/* ---- router's ports ---- */
int plat_port_of(const struct plat *p, u32 uni, u8 *port)
{
	(void)p;
	if (uni != 0u)
		return PLAT_CANNOT;
	*port = 0u;
	return PLAT_OK;
}

int plat_port_present(struct plat *p, u32 uni)
{
	(void)p;
	return uni == 0u ? 1 : 0;
}

int plat_port_set(struct plat *p, u32 uni, const struct plat_port *want)
{
	(void)p; (void)uni; (void)want;
	return PLAT_CANNOT;
}

int plat_port_drop(struct plat *p, u32 uni) { (void)p; (void)uni; return PLAT_CANNOT; }
int plat_host_port_on(struct plat *p) { (void)p; return PLAT_OK; }

int plat_port_on(struct plat *p, u32 uni, bool on, struct plat_link *l)
{
	if (uni != 0u)
		return PLAT_CANNOT;
	if (p->using_kit) {
		*l = (struct plat_link){ .up = on, .half = false, .mbps = on ? 10000u : 0u };
		return 1;
	}
	bool up = false;
	u32 mbps = 0u;
	(void)pon_hal_lan_status(&up, &mbps);
	*l = (struct plat_link){ .up = up, .half = false, .mbps = mbps };
	return 1;
}

int plat_port_pass(struct plat *p, u32 uni, enum plat_pass what) { (void)p; (void)uni; (void)what; return PLAT_CANNOT; }

int plat_port_works(struct plat *p, u32 uni, bool *works)
{
	(void)p;
	if (uni != 0u)
		return PLAT_CANNOT;
	*works = true;
	return PLAT_OK;
}

int plat_port_type(struct plat *p, u32 uni, u8 *type)
{
	if (uni != 0u)
		return PLAT_CANNOT;
	u32 mbps = 10000u;
	if (!p->using_kit) {
		bool up = false;
		(void)pon_hal_lan_status(&up, &mbps);
	}
	/* G.988 Table 9.1.5-1: 49 = 10G, 48 = 2.5G/multi, 47 = 10/100/1000BASE-T */
	*type = mbps >= 10000u ? 49u : mbps >= 2500u ? 48u : 47u;
	return PLAT_OK;
}

int plat_port_auth_off(struct plat *p, u32 uni) { (void)p; (void)uni; return PLAT_CANNOT; }
int plat_loop_init(struct plat *p) { (void)p; return PLAT_CANNOT; }
int plat_loop_watch(struct plat *p, u32 uni, bool on, bool cut) { (void)p; (void)uni; (void)on; (void)cut; return PLAT_CANNOT; }
int plat_loop_send(struct plat *p, u32 uni, u16 svlan, u16 cvlan) { (void)p; (void)uni; (void)svlan; (void)cvlan; return PLAT_CANNOT; }
int plat_loop_cut(struct plat *p, u32 uni) { (void)p; (void)uni; return PLAT_CANNOT; }

/* ---- light (ANI-G ME 263 attr 10 / 14 live SFF-8472 optical power) ---- */
int plat_light_get(struct plat *p, enum plat_light what, u16 *v)
{
	struct pon_hal_ddm ddm;

	if (p->using_kit) {
		if (what == PLAT_L_RX || what == PLAT_L_TX || what == PLAT_L_RX_UW || what == PLAT_L_TX_UW) {
			*v = 0x8000u;
			return PLAT_OK;
		}
		return PLAT_CANNOT;
	}
	if (pon_hal_ddm_read(&ddm) < 0)
		return PLAT_FAILED;
	switch (what) {
	case PLAT_L_RX:
		*v = nw_to_g988_db(ddm.rx_nw, false);
		return PLAT_OK;
	case PLAT_L_TX:
		*v = nw_to_g988_db(ddm.tx_nw, false);
		return PLAT_OK;
	case PLAT_L_RX_UW:
		*v = nw_to_g988_db(ddm.rx_nw, true);
		return PLAT_OK;
	case PLAT_L_TX_UW:
		*v = nw_to_g988_db(ddm.tx_nw, true);
		return PLAT_OK;
	case PLAT_L_VOLT:
		*v = (u16)((ddm.vcc_mv + 10u) / 20u);
		return PLAT_OK;
	case PLAT_L_BIAS:
		*v = (u16)((ddm.bias_ua + 1u) / 2u);
		return PLAT_OK;
	case PLAT_L_TEMP:
		*v = ddm.raw_temp;
		return PLAT_OK;
	default:
		return PLAT_CANNOT;
	}
}

int plat_light_limits_set(struct plat *p, const struct plat_light_limits *l) { (void)p; (void)l; return PLAT_CANNOT; }

void plat_light_words(struct plat *p, char *out, u32 cap)
{
	struct pon_hal_ddm ddm;
	if (!out || !cap)
		return;
	if (p->using_kit || pon_hal_ddm_read(&ddm) < 0) {
		out[0] = 0;
		return;
	}
	s16 rx = (s16)nw_to_g988_db(ddm.rx_nw, false);
	s16 tx = (s16)nw_to_g988_db(ddm.tx_nw, false);
	s32 rx_c = (s32)rx * 2 / 10;
	s32 tx_c = (s32)tx * 2 / 10;
	snprintf(out, cap, "rx %s%d.%02d dBm, tx %s%d.%02d dBm",
		 rx_c < 0 ? "-" : "", (rx_c < 0 ? -rx_c : rx_c) / 100, (rx_c < 0 ? -rx_c : rx_c) % 100,
		 tx_c < 0 ? "-" : "", (tx_c < 0 ? -tx_c : tx_c) / 100, (tx_c < 0 ? -tx_c : tx_c) % 100);
}

/* ---- counters ---- */
int plat_count_get(struct plat *p, enum plat_count of, u32 key, enum plat_span span, u64 *v)
{
	(void)key;
	(void)span;
	if (p->using_kit) {
		switch (of) {
		case PLAT_CT_PORT: memset(v, 0, PLAT_PORT_N * sizeof *v); return PLAT_OK;
		case PLAT_CT_GEM:  memset(v, 0, PLAT_GEM_N * sizeof *v); return PLAT_OK;
		case PLAT_CT_FEC:  memset(v, 0, PLAT_FEC_N * sizeof *v); return PLAT_OK;
		default:           return PLAT_CANNOT;
		}
	}
	return PLAT_CANNOT;
}

/* ---- time, sleep, version, images ---- */
int plat_tod_set(struct plat *p, const struct plat_tod *t) { (void)p; (void)t; return PLAT_CANNOT; }
int plat_quarter_restart(struct plat *p) { p->quarter_epoch_ms = mono_ms(); return PLAT_OK; }
int plat_sleep_set(struct plat *p, const struct plat_sleep *s) { (void)p; (void)s; return PLAT_CANNOT; }

int plat_version_get(struct plat *p, char *out, u32 cap)
{
	if (p->using_kit) {
		strlcpy(out, "Saturn-CA8271S-kit", cap);
		return PLAT_OK;
	}
	return pon_hal_fw_version_get(out, cap) == 0 ? PLAT_OK : PLAT_CANNOT;
}

enum plat_why plat_restart_reason(struct plat *p) { (void)p; return PLAT_WHY_UNKNOWN; }
int plat_images(struct plat *p, struct plat_image img[2]) { (void)p; (void)img; return PLAT_CANNOT; }

/* ---- forwarding: plan_walk + pon_hal_svc_sync ---- */
static int find_tcont_by_key(const struct plat *p, plat_key k)
{
	for (u32 i = 0; i < SAT_TCONTS_MAX; i++)
		if (p->tconts[i].used && p->tconts[i].key == k)
			return (int)i;
	return -1;
}

static int find_queue_tcont_idx(const struct plat *p, plat_key qkey)
{
	for (u32 i = 0; i < SAT_QUEUES_MAX; i++)
		if (p->queues[i].used && p->queues[i].key == qkey)
			return find_tcont_by_key(p, p->queues[i].tcont);
	return -1;
}

static u16 find_gem_alloc(const struct plat *p, u16 gid)
{
	for (u32 i = 0; i < SAT_GEMS_MAX; i++)
		if (p->gems[i].used && p->gems[i].id == gid)
			return p->gems[i].alloc_id;
	return 0u;
}

static int sat_plan_clear(void *hw)
{
	struct plat *p = hw;
	if (!p->using_kit) {
		for (u32 i = 0; i < SAT_GEMS_MAX; i++) {
			if (p->gems[i].used) {
				u8 w[4];
				sat_put_u32(w, p->gems[i].id);
				(void)pon_hal_omcid_ioctl(false, 0x80040405u, w, sizeof w);
			}
		}
		for (u32 i = 0; i < SAT_TCONTS_MAX; i++) {
			if (p->tconts[i].used) {
				u8 w[4];
				sat_put_u32(w, i);
				(void)pon_hal_omcid_ioctl(false, 0x8004041eu, w, sizeof w);
			}
		}
	}
	memset(p->tconts, 0, sizeof p->tconts);
	memset(p->queues, 0, sizeof p->queues);
	memset(p->gems, 0, sizeof p->gems);
	p->rules_synced = false;
	return PLAT_OK;
}

static int sat_plan_add(void *hw, plat_key key, const void *obj, struct plat_outcome *x)
{
	struct plat *p = hw;
	(void)x;

	switch (plat_key_kind(key)) {
	case PLAT_K_TCONT: {
		const struct plat_tcont *tc = obj;
		int idx = find_tcont_by_key(p, key);
		if (idx < 0) {
			for (u32 i = 0; i < SAT_TCONTS_MAX; i++)
				if (!p->tconts[i].used) { idx = (int)i; break; }
		}
		if (idx < 0)
			return PLAT_FULL;
		if (!p->using_kit) {
			u8 cbuf[8] = { 0 }, sbuf[16] = { 0 };
			sat_put_u32(cbuf + 0, (u32)idx);
			sat_put_u32(cbuf + 4, tc->weighted ? 1u : 0u);
			(void)pon_hal_omcid_ioctl(false, 0x8008041bu, cbuf, sizeof cbuf);
			sat_put_u32(sbuf + 0, (u32)idx);
			sat_put_u32(sbuf + 4, tc->alloc_id);
			sat_put_u32(sbuf + 8, (u32)idx);
			sat_put_u32(sbuf + 12, 127u);
			if (pon_hal_omcid_ioctl(false, 0x8010041cu, sbuf, sizeof sbuf) != 0)
				return PLAT_FAILED;
		}
		p->tconts[idx] = (struct sat_tcont_map){ .used = true, .key = key, .alloc_id = tc->alloc_id };
		return PLAT_OK;
	}
	case PLAT_K_QUEUE: {
		const struct plat_queue *q = obj;
		int idx = -1;
		for (u32 i = 0; i < SAT_QUEUES_MAX; i++) {
			if (p->queues[i].used && p->queues[i].key == key) { idx = (int)i; break; }
			if (!p->queues[i].used && idx < 0) idx = (int)i;
		}
		if (idx < 0)
			return PLAT_FULL;
		p->queues[idx] = (struct sat_queue_map){ .used = true, .key = key, .tcont = q->tcont };
		return PLAT_OK;
	}
	case PLAT_K_GEM: {
		const struct plat_gem *g = obj;
		int idx = -1;
		for (u32 i = 0; i < SAT_GEMS_MAX; i++) {
			if (p->gems[i].used && p->gems[i].key == key) { idx = (int)i; break; }
			if (!p->gems[i].used && idx < 0) idx = (int)i;
		}
		if (idx < 0)
			return PLAT_FULL;
		int tcont_idx = (g->queue_up != PLAT_NO_KEY) ? find_queue_tcont_idx(p, g->queue_up) : -1;
		u16 alloc_id = (tcont_idx >= 0) ? p->tconts[tcont_idx].alloc_id : 0u;
		u32 slot = (u32)(idx + 1);
		if (!p->using_kit) {
			u8 gbuf[28] = { 0 };
			u32 dir = (g->up && g->down) ? 3u : g->up ? 1u : 2u;
			sat_put_u32(gbuf + 0, g->id);
			sat_put_u32(gbuf + 8, 0u);                  /* is_omci */
			sat_put_u32(gbuf + 12, g->multicast ? 1u : 0u);
			sat_put_u32(gbuf + 16, dir);
			sat_put_u32(gbuf + 20, 1u);                 /* enable */
			sat_put_u32(gbuf + 24, g->key_ring);        /* enc */
			if (pon_hal_omcid_ioctl(false, 0xc01c0404u, gbuf, sizeof gbuf) != 0)
				return PLAT_FAILED;
			slot = sat_take_u32(gbuf + 4);
		}
		p->gems[idx] = (struct sat_gem_map){
			.used = true, .key = key, .id = g->id, .alloc_id = alloc_id, .slot = slot
		};
		return PLAT_OK;
	}
	case PLAT_K_VUP:
	case PLAT_K_VDOWN:
	case PLAT_K_BRIDGE:
	case PLAT_K_SERVICE:
	case PLAT_K_ROUTER:
	case PLAT_K_SELF:
	case PLAT_K_MANAGEMENT:
		return PLAT_OK;
	default:
		return PLAT_CANNOT;
	}
}

static int sat_plan_remove(void *hw, plat_key key, const void *was)
{
	struct plat *p = hw;
	(void)was;

	switch (plat_key_kind(key)) {
	case PLAT_K_TCONT: {
		int idx = find_tcont_by_key(p, key);
		if (idx >= 0) {
			if (!p->using_kit) {
				u8 w[4];
				sat_put_u32(w, (u32)idx);
				(void)pon_hal_omcid_ioctl(false, 0x8004041eu, w, sizeof w);
			}
			p->tconts[idx].used = false;
		}
		return PLAT_OK;
	}
	case PLAT_K_QUEUE:
		for (u32 i = 0; i < SAT_QUEUES_MAX; i++)
			if (p->queues[i].used && p->queues[i].key == key)
				p->queues[i].used = false;
		return PLAT_OK;
	case PLAT_K_GEM:
		for (u32 i = 0; i < SAT_GEMS_MAX; i++) {
			if (p->gems[i].used && p->gems[i].key == key) {
				if (!p->using_kit) {
					u8 w[4];
					sat_put_u32(w, p->gems[i].id);
					(void)pon_hal_omcid_ioctl(false, 0x80040405u, w, sizeof w);
				}
				p->gems[i].used = false;
				break;
			}
		}
		return PLAT_OK;
	default:
		return PLAT_OK;
	}
}

static const struct plan_ops saturn_plan_ops = {
	.clear = sat_plan_clear,
	.add = sat_plan_add,
	.change = NULL,
	.remove = sat_plan_remove,
};

static void sat_svc_rule_push(struct pon_hal_svc_rule *rules, u32 *nr, u32 cap,
			      u16 gid, u16 alloc_id, s32 rvid, s32 ovid, s8 rpcp, s8 opcp, bool mc)
{
	/* Preserve OMCID_PL_VID_UNTAGGED (-1 == PON_HAL_SVC_VID_UNTAGGED) for Saturn uvlan/PVID! */
	if (rvid == OMCID_PL_VID_NULL || ovid == OMCID_PL_VID_NULL)
		return;
	for (u32 k = 0; k < *nr; k++) {
		if (rules[k].gem_id == gid &&
		    rules[k].router_vid == rvid &&
		    rules[k].olt_vid == ovid &&
		    rules[k].mc == mc) {
			if (rules[k].alloc_id == 0u && alloc_id != 0u)
				rules[k].alloc_id = alloc_id;
			if (rules[k].router_pcp < 0 && rpcp >= 0)
				rules[k].router_pcp = rpcp;
			if (rules[k].olt_pcp < 0 && opcp >= 0)
				rules[k].olt_pcp = opcp;
			return;
		}
	}
	if (*nr < cap) {
		memset(&rules[*nr], 0, sizeof rules[*nr]);
		rules[*nr].gem_id = gid;
		rules[*nr].alloc_id = alloc_id;
		rules[*nr].router_vid = rvid;
		rules[*nr].olt_vid = ovid;
		rules[*nr].router_pcp = rpcp;
		rules[*nr].olt_pcp = opcp;
		rules[*nr].mc = mc;
		(*nr)++;
	}
}

static void saturn_sync_forwarding(struct plat *p)
{
	const struct omcid_pl_map *m = omcid_place_map();
	struct pon_hal_svc_rule rules[32];
	u32 nr = 0u;

	if (!pon_hal_is_active() || !m || !m->compiled)
		return;

	for (u32 i = 0; i < m->nsvc; i++) {
		const struct omcid_pl_svc *s = &m->svc[i];
		if (s->video || s->absent_uni || !s->ngem)
			continue;
		for (u32 g = 0; g < s->ngem; g++) {
			u16 gid = s->gem[g].id;
			u16 alloc_id = (s->gem[g].has_alloc && s->gem[g].alloc &&
					s->gem[g].alloc != 0x00ffu && s->gem[g].alloc != 0xffffu)
					? s->gem[g].alloc : find_gem_alloc(p, gid);
			if (gid == 0u)
				continue;
			if (s->nds > 0u) {
				for (u32 j = 0; j < s->nds; j++) {
					s8 rpcp = (s->ds[j].pcp >= 0 && s->ds[j].pcp <= 7) ? s->ds[j].pcp : -1;
					s8 opcp = -1;
					if (!s->mc) {
						for (u32 k = 0; k < s->nus; k++) {
							if (s->us[k].router_vid == s->ds[j].router_vid &&
							    s->us[k].olt_vid == s->ds[j].olt_vid &&
							    s->us[k].pcp >= 0 && s->us[k].pcp <= 7) {
								opcp = s->us[k].pcp;
								break;
							}
						}
					}
					sat_svc_rule_push(rules, &nr, 32u, gid, alloc_id,
							  s->ds[j].router_vid, s->ds[j].olt_vid,
							  rpcp, opcp, s->mc);
				}
			} else if (s->nus > 0u) {
				s8 opcp = (s->us[0].pcp >= 0 && s->us[0].pcp <= 7) ? s->us[0].pcp : -1;
				sat_svc_rule_push(rules, &nr, 32u, gid, alloc_id,
						  s->us[0].router_vid, s->us[0].olt_vid,
						  -1, opcp, s->mc);
			}
		}
	}

	/* Drop shadowed identity rules when an explicit translation rule exists for the same (mc, gem_id, olt_vid) */
	{
		u32 keep = 0u;
		for (u32 i = 0u; i < nr; i++) {
			bool shadowed = false;
			if (rules[i].router_vid == rules[i].olt_vid &&
			    rules[i].olt_vid >= 1 && rules[i].olt_vid <= 4094) {
				for (u32 j = 0u; j < nr; j++) {
					if (j != i && rules[j].mc == rules[i].mc &&
					    rules[j].gem_id == rules[i].gem_id &&
					    rules[j].olt_vid == rules[i].olt_vid &&
					    rules[j].router_vid != rules[j].olt_vid) {
						shadowed = true;
						break;
					}
				}
			}
			if (!shadowed)
				rules[keep++] = rules[i];
		}
		nr = keep;
	}

	if (p->rules_synced && nr == p->last_nr &&
	    (nr == 0u || memcmp(p->last_rules, rules, nr * sizeof rules[0]) == 0))
		return;
	if (nr)
		memcpy(p->last_rules, rules, nr * sizeof rules[0]);
	p->last_nr = nr;
	p->rules_synced = true;
	pon_hal_svc_sync(rules, nr);
}

int plat_plan_apply(struct plat *p, const struct plat_plan *now, const struct plat_plan *was,
		    const plat_key *unsure, u32 nunsure, struct plat_outcome *o, u32 *n)
{
	int rc = plan_walk(&saturn_plan_ops, p, now, was, unsure, nunsure, o, n);
	if (rc == 0 && !p->using_kit)
		saturn_sync_forwarding(p);
	return rc;
}

int plat_group_set(struct plat *p, const struct plat_group *g) { (void)p; (void)g; return PLAT_CANNOT; }
int plat_group_del(struct plat *p, const struct plat_group *g) { (void)p; (void)g; return PLAT_CANNOT; }
