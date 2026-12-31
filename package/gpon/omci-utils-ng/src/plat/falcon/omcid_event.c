/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_event.c — the OMCI channel: what the driver's event queues say, in the words of omcid_plat.h, and the messages sent. */
#include "plat/falcon/falcon.h"
#include "omcid_uni.h"     /* omci_api_lan_port_cfg_check */
#include <errno.h>
#include <string.h>

/* Mbit/s by the driver's speed code (0 auto, 1 10, 2 100, 3 200, 4 1000, 5 2500) */
static u32 mbps(u32 code)
{
	static const u16 t[] = { 0, 10, 100, 200, 1000, 2500 };
	return code < ARRAY_LEN(t) ? t[code] : 0u;
}

void falcon_onu_event(struct plat *p, u32 id, const u8 *data, u32 len, struct plat_event *e)
{
	e->ev = PLAT_EV_NONE;
	switch (id) {
	case OMCID_ONU_EV_PLOAM_STATE:
		if (len < 8)
			return;
		e->ev = PLAT_EV_SIGNIN;
		e->u.signin = (struct plat_signin){ get_be32(data), get_be32(data + 4) };
		return;
	case OMCID_ONU_EV_LINK_STATE_CHANGE:
		if (len < 20 || omci_api_lan_port_cfg_check(p->ctx, (u8)get_be32(data)) != 0)
			return;
		e->ev = PLAT_EV_LINK;
		e->u.link.port = (u8)get_be32(data);
		e->u.link.l = (struct plat_link){ get_be32(data + 8) != 0, get_be32(data + 16) == 2, mbps(get_be32(data + 12)) };
		return;
	case OMCID_EV_INTERVAL_END:
		e->ev = PLAT_EV_QUARTER;
		return;
	case OMCID_ONU_EV_ALARM:
		if (len < 8 || get_be32(data) > 1)
			return;
		e->ev = PLAT_EV_ALARM;
		e->u.alarm.code = get_be32(data) ? PLAT_AL_SIGNAL_FAIL : PLAT_AL_SIGNAL_DEGRADE;
		e->u.alarm.on = get_be32(data + 4) != 0;
		return;
	case OMCID_ONU_EV_LAN_PORT_INIT:
		if (len < 8)
			return;
		e->ev = PLAT_EV_PORT;
		e->u.port.port = (u8)get_be32(data);
		e->u.port.on = get_be32(data + 4) != 0;
		return;
	case OMCID_ONU_EV_LAN_LOOP_DETECT:
		if (len < 4)
			return;
		e->ev = PLAT_EV_LOOP;
		e->u.loop.port = (u8)get_be32(data);
		return;
	default:
		return;
	}
}

void falcon_optic_event(struct plat *p, u32 id, const u8 *data, u32 len, struct plat_event *e)
{
	static const struct { u8 code, alarm; } t[] = {
		{ 5, PLAT_AL_TEMP_WARN }, { 6, PLAT_AL_TEMP_HIGH }, { 7, PLAT_AL_BIAS }, { 8, PLAT_AL_TX_HIGH }, { 9, PLAT_AL_TX_LOW },
		{ 10, PLAT_AL_RX_HIGH }, { 11, PLAT_AL_RX_LOW } };
	u32 code;
	(void)p;
	e->ev = PLAT_EV_NONE;
	if (id != OMCID_OPTIC_EV_ALARM || len < 8)
		return;
	code = get_be32(data);
	e->u.alarm.on = get_be32(data + 4) != 0;
	for (u32 i = 0; i < ARRAY_LEN(t); i++)
		if (t[i].code == code) {
			if ((code == 8 || code == 9) && falcon_alarm_held(code, e->u.alarm.on))
				return;                 /* measured against limits that are not this laser's yet */
			e->ev = PLAT_EV_ALARM;
			e->u.alarm.code = (enum plat_alarm)t[i].alarm;
			return;
		}
}

/* ---- the OMCI channel's other direction, and a firmware image's sections ---- */
int plat_omci_send(struct plat *p, const u8 *msg, u32 len)
{
	static u8 ex[4 + OMCI_FRAME_MAX];      /* {the length, the message} */
	int rc = 0;
	if (!p || !len || len > OMCI_FRAME_MAX)
		return PLAT_FAILED;
	set_be32(ex, len);
	memcpy(ex + 4, msg, len);
	if (p->dev_issue_fd)
		rc = p->dev_issue_fd(p->ctx, OMCID_FD_ONU, OMCID_IOC_OMCI_SEND, ex, len + 4u);
	else if (p->dev_issue)
		rc = p->dev_issue(p->ctx, OMCID_IOC_OMCI_SEND, ex, len + 4u);
	return rc >= 0 ? PLAT_OK : PLAT_FAILED;
}

struct window_io { u32 len; u8 data[7936]; };
int plat_sections_put(struct plat *p, const u8 *window, u32 len)
{
	static struct window_io win;
	if (len > sizeof win.data)
		return PLAT_FAILED;
	memset(&win, 0, sizeof win);
	win.len = len;
	memcpy(win.data, window, len);
	return falcon_said(omci_api_issue(p ? p->ctx : NULL, OMCID_IOC_GPE_OMCI_WINDOW_SET, &win, (u32)sizeof win));
}
