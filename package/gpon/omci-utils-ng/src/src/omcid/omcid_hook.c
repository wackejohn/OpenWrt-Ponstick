/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_hook.h"
#include "omci_counters.h"   /* the OMCI counters */
#include "omci_wire.h"
#include "base/base.h"
#include "omcid.h"
#include "omcid_detect.h"
#include <errno.h>
#include <string.h>


/* a big-endian halfword of a message */
static u16 rd16(const u8 *p)
{
	return (u16)(((u16)p[0] << 8) | (u16)p[1]);
}

/* class id -> slot, for ids below OMIO_ME_CLASS_LIMIT (one load; unlisted ids read 0 = "other") */
#define SLOT(c, s) [c] = s
static const u8 me_slot_tab[OMIO_ME_CLASS_LIMIT] = {
	SLOT(2, 1), SLOT(7, 2), SLOT(47, 3), SLOT(84, 4), SLOT(130, 5), SLOT(131, 6), SLOT(171, 7), SLOT(256, 8),
	SLOT(257, 9), SLOT(262, 10), SLOT(266, 11), SLOT(268, 12),
};
#undef SLOT

static inline __attribute__((always_inline)) u32 me_slot(u16 cls)
{
	return cls < OMIO_ME_CLASS_LIMIT ? me_slot_tab[cls] : 0u;
}

u32 omio_me_slot(u16 cls)
{
	return me_slot(cls);
}

/* One error-ring record (omci_counters.h struct omio_err). Runs only for a response with a non-zero result. always_inline,
 * and no call inside (the ME word is built from byte loads): an out-of-line call made omio_count a non-leaf with
 * a stack frame that EVERY counted message paid (5 to 6 instructions more). seq = 2n+2 names
 * the record (a reader tells a slot of an earlier lap, or one never written, by it). No payload byte is stored: message
 * bytes 4..7 are the ME class and instance. */
static inline __attribute__((always_inline)) void ring_put(struct omio_stats *s, u32 dir, u32 action, u32 r,
							   const u8 *m, u32 now)
{
	u32 n = s->err_head++;
	struct omio_err *e = &s->err[n % OMIO_ERR_SLOTS];
	e->clock_s = now;
	e->me = (u32)m[4] << 24 | (u32)m[5] << 16 | (u32)m[6] << 8 | (u32)m[7];
	e->info = dir << 16 | action << 8 | r;
	e->seq = 2u * n + 2u;
}

/* which OMIO_ME_* counter a request action feeds; 4 = none */
static inline __attribute__((always_inline)) u32 me_op(u32 action)
{
	return action == OMIO_ACT_CREATE ? OMIO_ME_CREATE : action == OMIO_ACT_DELETE ? OMIO_ME_DELETE :
	       action == OMIO_ACT_SET ? OMIO_ME_SET : 4u;
}

void omio_count(struct omio_stats *s, u32 dir, const u8 *m, u32 len)
{
	struct omio_dir_stats *d;
	u32 mt, action, op, now, rpos, r;
	u16 cls;

	if (len < 8u) { s->short_msg++; return; }
	if (m[3] != OMIO_DEV_BASE && m[3] != OMIO_DEV_EXT) { s->other_dev++; return; }
	d = &s->dir[dir & 1u];
	mt = m[2];
	action = mt & OMIO_MT_ACTION;
	now = s->clock_s;
	d->last_s = now;
	d->action[action]++;
	d->arak[(mt >> 5) & 3u]++;
	if (m[3] == OMIO_DEV_EXT) d->extended++;
	if (mt & OMIO_MT_AR) {                                    /* a request */
		cls = rd16(m + 4);
		op = me_op(action);
		if (op < 4u) {
			s->me[me_slot(cls)][op]++;
		} else if (cls == OMIO_CLASS_DATA && action == OMIO_ACT_RESET) {
			s->mib_reset++;
			s->mib_reset_last_s = now;
		} else if (cls == OMIO_CLASS_DATA && action == OMIO_ACT_MIB_UPLOAD) {
			s->mib_upload++;
			s->mib_upload_last_s = now;
		}
	} else if ((mt & OMIO_MT_AK) && ((OMIO_RESULT_ACTIONS >> action) & 1u)) {   /* a response with a result */
		rpos = m[3] == OMIO_DEV_EXT ? 10u : 8u;
		if (len <= rpos) return;
		r = m[rpos] & 15u;
		d->result[r]++;
		if (r) {
			op = me_op(action);
			if (op < 4u) s->me[me_slot(rd16(m + 4))][OMIO_ME_ERR]++;
			ring_put(s, dir & 1u, action, r, m, now);
		}
	}
}

static struct omio_stats g_counts;

const struct omio_stats *omio_counters(void)
{
	return &g_counts;
}

/* omcid's loop: the clock word every stamp takes (once per pass, no clock read per message); the first call stamps created_s */
void omio_counters_clock(u64 now_ms)
{
	u32 s = (u32)(now_ms / 1000u);
	if (!g_counts.created_s)
		g_counts.created_s = s;
	g_counts.clock_s = s;
}

static u32 later(u32 a, u32 b) { return a > b ? a : b; }

void omio_counters_add(struct omio_stats *c, const struct omio_stats *p)
{
	u32 i, k;
	if (!c || !p)
		return;
	if (p->created_s && (!c->created_s || p->created_s < c->created_s))
		c->created_s = p->created_s;
	c->attaches += p->attaches;
	c->other_dev += p->other_dev;
	c->short_msg += p->short_msg;
	c->send_fail += p->send_fail;
	c->mib_reset += p->mib_reset;
	c->mib_reset_last_s = later(c->mib_reset_last_s, p->mib_reset_last_s);
	c->mib_upload += p->mib_upload;
	c->mib_upload_last_s = later(c->mib_upload_last_s, p->mib_upload_last_s);
	for (i = 0; i < 2; i++) {
		struct omio_dir_stats *d = &c->dir[i];
		const struct omio_dir_stats *e = &p->dir[i];
		d->last_s = later(d->last_s, e->last_s);
		d->extended += e->extended;
		for (k = 0; k < 4; k++) d->arak[k] += e->arak[k];
		for (k = 0; k < 32; k++) d->action[k] += e->action[k];
		for (k = 0; k < 16; k++) d->result[k] += e->result[k];
	}
	for (i = 0; i < OMIO_ME_SLOTS; i++)
		for (k = 0; k < 4; k++) c->me[i][k] += p->me[i][k];
	if (!c->err_head) {                      /* the previous omcid's last error answers, while this one has none of its own */
		c->err_head = p->err_head;
		memcpy(c->err, p->err, sizeof c->err);
	}
}

void omio_counters_restore(const struct omio_stats *prev)
{
	omio_counters_add(&g_counts, prev);
}

void omio_inproc_record_held(const u8 *msg, u32 len)
{
	if (!msg || len > 2048u)
		return;
	(void)omio_record(OMIO_DIR_UP, OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL, msg, len);
}

/* ---- the two ends of the channel ---- */
int omci_tx_wire(struct omci_ctx *ctx, const u8 *wire, u32 n)
{
	int rc = plat_omci_send(ctx->plat, wire, n);
	if (rc != PLAT_OK) {                   /* a message the chip refused did not go either */
		g_counts.send_fail++;
		omcid_api_omci_send_failed();
		return rc;
	}
	omio_count(&g_counts, OMIO_DIR_UP, wire, n);
	omcid_api_omci_count(OMIO_DIR_UP, wire, n);
	(void)omio_record(OMIO_DIR_UP, 0, wire, n);
	return 0;
}

int omci_tx(struct omci_ctx *ctx, const u8 *msg, u32 len)
{
	u32 n = omci_tx_wire_len(msg, len);
	int rc;
	if (!n)
		return -EINVAL;
	rc = omci_tx_wire(ctx, msg, n);
	if (rc >= 0)
		omcid_det_tx(msg, n);
	return rc;
}

#define RX_MAX 1972u
bool omci_rx(const u8 *msg, u32 len)
{
	if (len < 8u) {
		g_counts.short_msg++;
		return true;
	}
	omio_count(&g_counts, OMIO_DIR_DOWN, msg, len);
	omcid_api_omci_count(OMIO_DIR_DOWN, msg, len);
	(void)omio_record(OMIO_DIR_DOWN, 0, msg, len);
	return len <= RX_MAX;
}

void omio_hook_init(void)
{
	g_counts.attaches = 1u;
}
