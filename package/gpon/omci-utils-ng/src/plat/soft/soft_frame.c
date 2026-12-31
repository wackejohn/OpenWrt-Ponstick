/* SPDX-License-Identifier: GPL-2.0-only */
/* soft_frame.c — see soft_frame.h */
#include "soft_frame.h"
#include <string.h>

bool frame_is_tag(const struct plat_plan *p, u32 tpid)
{
	if (tpid == 0x8100u || tpid == 0x88a8u)
		return true;
	for (u32 i = 0; i < p->nvset; i++)
		for (u32 k = 0; k < p->vset[i].n; k++) {
			const struct plat_vrule *r = &p->vset[i].r[k];
			for (u32 t = 0; t < 2; t++)
				if ((t < r->tags && r->is[t].tpid != PLAT_ANY && r->is[t].tpid == tpid) ||
				    (t < r->push && r->put[t].tpid_from == PLAT_FROM_VALUE && r->put[t].tpid == tpid))
					return true;
		}
	return false;
}

u32 frame_tags(const struct plat_plan *p, const struct frame *f)
{
	u32 n = 0;
	while (n < 2 && f->len >= 18 + 4 * n && frame_is_tag(p, get_be16(f->b + 12 + 4 * n)))
		n++;
	return n;
}
u16 frame_tci(const struct frame *f, u32 i) { return (u16)get_be16(f->b + 14 + 4 * i); }

bool frame_dscp(const struct plat_plan *p, const struct frame *f, u8 *dscp)
{
	const u32 at = 12 + 4 * frame_tags(p, f);
	if (at + 4 > f->len)
		return false;
	if (get_be16(f->b + at) == 0x0800u)
		*dscp = f->b[at + 3] >> 2;
	else if (get_be16(f->b + at) == 0x86ddu)
		*dscp = (u8)(get_be16(f->b + at + 2) >> 6 & 0x3fu);
	else
		return false;
	return true;
}

/* ---- LEAVING ---- */
static u16 protocol(const struct plat_plan *p, const struct frame *f)
{
	static const u8 bc[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }, netbeui[6] = { 3, 0, 0, 0, 0, 1 };
	const u8 *d = f->b;
	const bool all = !memcmp(d, bc, 6);
	if (d[0] == 1 && !d[1] && d[2] == 0x5e)
		return PLAT_P_IP4_MC;
	if (d[0] == 0x33 && d[1] == 0x33)
		return PLAT_P_IP6_MC;
	if (d[0] == 1 && d[1] == 0x80 && d[2] == 0xc2 && !d[3] && !d[4])
		return PLAT_P_BRIDGE_MGMT;
	if (!memcmp(d, netbeui, 6))
		return PLAT_P_NETBEUI;
	switch (get_be16(d + 12 + 4 * frame_tags(p, f))) {
	case 0x0800: return all ? PLAT_P_IP4_BC : 0;
	case 0x8863: return all ? PLAT_P_PPPOE_BC : 0;
	case 0x0806: return PLAT_P_ARP;
	case 0x8035: return PLAT_P_RARP;
	case 0x8137: return PLAT_P_IPX;
	case 0x809b: case 0x80f3: return PLAT_P_APPLETALK;
	default:     return 0;
	}
}

bool frame_leaves(const struct plat_plan *p, u16 drop, const struct plat_mac *m, u32 n, const struct frame *f)
{
	bool only[2] = { false, false }, found[2] = { false, false };
	if (drop & protocol(p, f))
		return false;
	for (u32 i = 0; i < n; i++) {
		const bool hit = !memcmp(m[i].addr, f->b + (m[i].source ? 6 : 0), 6);
		if (m[i].drop && hit)
			return false;
		only[m[i].source] |= !m[i].drop;
		found[m[i].source] |= hit;
	}
	return (!only[0] || found[0]) && (!only[1] || found[1]);
}

bool frame_take(struct frame *f, const u8 *eth, u32 len)
{
	if (len < 14 || len > SOFT_FRAME - 8)
		return false;
	memcpy(f->b, eth, len);
	f->len = len;
	return true;
}

static u16 port_limit(const struct plat_plan *p, plat_key port, plat_key *bridge)
{
	const void *o = plan_find(p, port);
	const bool svc = plat_key_kind(port) == PLAT_K_SERVICE;
	*bridge = !o ? PLAT_NO_KEY : svc ? ((const struct plat_service *)o)->bridge : ((const struct plat_end *)o)->bridge;
	return !o ? 0 : svc ? ((const struct plat_service *)o)->mac_limit : ((const struct plat_end *)o)->mac_limit;
}

void mac_forget(struct soft *s)
{
	for (u32 i = 0; i < s->nmac; ) {
		const struct soft_mac *m = &s->mac[i];
		const struct plat_bridge *b = plan_find(s->p, m->bridge);
		plat_key on;
		(void)port_limit(s->p, m->port, &on);
		if (b && on == m->bridge && s->now_s - m->seen_s <= b->aging_s)
			i++;
		else
			s->mac[i] = s->mac[--s->nmac];
	}
}

struct soft_mac *mac_known(struct soft *s, plat_key bridge, u16 table, const u8 *mac)
{
	for (u32 i = 0; i < s->nmac; i++)
		if (s->mac[i].bridge == bridge && s->mac[i].table == table && !memcmp(s->mac[i].mac, mac, 6))
			return &s->mac[i];
	return NULL;
}

bool mac_learn(struct soft *s, plat_key bridge, u16 table, plat_key port, const u8 *mac)
{
	struct soft_mac *m = mac_known(s, bridge, table, mac);
	plat_key on;
	const u16 limit = port_limit(s->p, port, &on);
	u32 have = 0;
	if (mac[0] & 1u)
		return true;
	for (u32 i = 0; i < s->nmac; i++)
		have += s->mac[i].port == port;
	if ((!m || m->port != port) && limit && have >= limit)
		return false;
	if (!m && s->nmac == SOFT_MACS)
		return true;
	if (!m)
		m = &s->mac[s->nmac++];
	*m = (struct soft_mac){ .table = table, .bridge = bridge, .port = port, .seen_s = s->now_s };
	memcpy(m->mac, mac, 6);
	return true;
}

bool frame_is_join(const struct plat_plan *p, const struct frame *f)
{
	const u8 *q = f->b + 12 + 4 * frame_tags(p, f), *end = f->b + f->len;
	if (get_be16(q) == 0x0800u)
		return q + 12 <= end && q[11] == 2;
	if (get_be16(q) != 0x86ddu || q + 51 > end || q[8] != 0 || q[42] != 58)
		return false;
	return (q[50] >= 130 && q[50] <= 132) || q[50] == 143;
}

bool frame_is_local(const struct soft *s, const struct frame *f)
{
	static const u8 none[16];
	const u8 *q = f->b + 12 + 4 * frame_tags(s->p, f), *end = f->b + f->len;
	if (memcmp(s->own_mac, none, 6) && !memcmp(f->b, s->own_mac, 6))
		return true;
	if (get_be16(q) == 0x0806u && q + 30 <= end)                /* ARP: who has our address */
		return memcmp(s->own_ip4, none, 4) && !memcmp(q + 26, s->own_ip4, 4);
	return get_be16(q) == 0x86ddu && q + 66 <= end && q[8] == 58 && q[42] == 135 && memcmp(s->own_ip6, none, 16) && !memcmp(q + 50, s->own_ip6, 16);
}

