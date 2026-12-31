/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_api_line.c — the PON line's switch, the sign-in state, the serial number and the PLOAM password the driver signs in with, the
 * identity the module's EEPROM holds. */
#include "plat/falcon/falcon.h"
#include "omcid_vlan.h"
#include "plat/plan/plan_feed.h"
#include "base/base.h"
#include <string.h>

const struct plat_caps *plat_caps(const struct plat *p)
{
	static struct plat_caps caps = { .pon = PLAT_PON_GPON, .bridges = OMCID_GPE_MAX_BRIDGES, .mappers = OMCID_GPE_PMAPPER_TABLE_SIZE,
					.vlan_rules = OMCID_EXT_VLAN_RULES,
					/* shown: the chip has 32 T-CONTs, 256 queues and 256 GEM ports; the queues' length in segments of 512 bytes */
					.tconts = 8, .queues_up = 8, .router_ports = 1, .queues_down = 8, .gem_ports = 64,
					.queue_bytes_up = 1280u * 512u, .queue_bytes_down = 512u * 512u,
					.reading_fails_get = true , .id_at_boot = true  };
	caps.bridge_ports = p ? p->cap[OMCID_CAP_MAX_BRIDGE_PORT] : 0;   /* read at plat_begin */
	return &caps;
}

/* The two images are U-Boot's, by its names for them: omcid reads those, and without them it does not start */
int plat_images(struct plat *p, struct plat_image img[2]) { (void)p; (void)img; return PLAT_FAILED; }

/* omcid drives this chip entity by entity, no plan is handed over (plat/plan/plan_feed.h) */
u64  plan_loop(struct omci_ctx *ctx, u64 now_ms) { (void)ctx; (void)now_ms; return 0; }
void plan_joins(int answer) { (void)answer; }
int  plan_service(u16 me47, const char **code, char *why, u32 cap) { (void)me47; (void)code; (void)why; (void)cap; return -1; }

int plat_id_get(struct plat *p, u32 which, struct plat_id *id)
{
	int rc = 0;
	memset(id, 0, sizeof *id);
	if (which & PLAT_ID_SERIAL)
		rc = omci_api_issue(p ? p->ctx : NULL, OMCID_IOC_GTC_SN_GET, id->serial, sizeof id->serial);
	if (rc == 0 && (which & PLAT_ID_PASSWORD))
		rc = omci_api_issue(p ? p->ctx : NULL, OMCID_IOC_GTC_PW_GET, id->password, sizeof id->password);
	return falcon_said(rc);
}

int plat_id_set(struct plat *p, u32 which, const struct plat_id *id)
{
	struct plat_id v = *id;
	int rc = 0, r;
	if (which & PLAT_ID_SERIAL)
		rc = omci_api_issue_fd(p->ctx, OMCID_FD_ONU, OMCID_IOC_GTC_SN_SET, v.serial, sizeof v.serial);
	if (which & PLAT_ID_PASSWORD) {
		r = omci_api_issue_fd(p->ctx, OMCID_FD_ONU, OMCID_IOC_GTC_PW_SET, v.password, sizeof v.password);
		rc = rc ? rc : r;
	}
	explicit_bzero(&v, sizeof v);
	return falcon_said(rc);
}

int plat_signin_get(struct plat *p, struct plat_signin *s)
{
	u32 st[3] = { 0, 0, 0 };
	int rc = omci_api_issue_fd(p->ctx, OMCID_FD_ONU, OMCID_IOC_PLOAM_STATE_GET, st, sizeof st);
	if (rc == 0)
		*s = (struct plat_signin){ st[0], st[1] };
	return falcon_said(rc);
}

int plat_line_get(struct plat *p, bool *on)
{
	u32 le = 0;
	int rc = omci_api_issue_fd(p->ctx, OMCID_FD_ONU, OMCID_IOC_ONU_LINE_ENABLE_GET, &le, 4);
	if (rc == 0)
		*on = le == 1;   /* plat_start's own test */
	return falcon_said(rc);
}

int plat_line_set(struct plat *p, bool on)
{
	u32 le = on;
	return falcon_said(omci_api_issue_fd(p->ctx, OMCID_FD_ONU, OMCID_IOC_ONU_LINE_ENABLE_SET, &le, 4));
}

int plat_ranging_get(struct plat *p, struct plat_ranging *r)
{
	u8 s[OMCID_SZ_GTC_STATUS];
	int rc;
	memset(s, 0, sizeof s);
	rc = omci_api_issue(p ? p->ctx : NULL, OMCID_IOC_GTC_STATUS_GET, s, sizeof s);
	if (rc == 0)
		*r = (struct plat_ranging){ get_be32(s + 0x1c), (u16)get_be32(s + 0x24) };
	return falcon_said(rc);
}

int falcon_eeprom_get(int (*ioctl)(void *user, u32 page, u32 cmd, void *payload, u32 size), void *user, u32 page, u16 at, u8 *buf, u16 len)
{
	u8 pl[OMCID_SFP_PAYLOAD];
	int rc;
	if (!buf || (u32)len > OMCID_SFP_PAYLOAD - 4u)
		return OMCI_API_ERROR;
	memset(pl, 0, sizeof pl);
	set_be16(pl, len);
	set_be16(pl + 2, at);
	rc = ioctl(user, page, OMCID_IOC_SFP_EEPROM_GET, pl, sizeof pl);
	if (rc >= 0)
		memcpy(buf, pl + 4, len);
	return rc;
}

/* ---- the replies of the driver's command lines ---- */
/* "errorcode=0 form=32 value=0x4 " */
bool falcon_text_reg(const char *reply, u32 *value)
{
	const char *v;
	u32 x = 0, nd = 0;
	if (!reply || !str_startswith(reply, "errorcode=0 ") || !(v = strstr(reply, "value=0x")))
		return false;
	for (v += 8; nd < 8; v++, nd++) {
		char c = *v;
		u32 d;
		if (c >= '0' && c <= '9')
			d = (u32)(c - '0');
		else if ((c | 0x20) >= 'a' && (c | 0x20) <= 'f')
			d = (u32)((c | 0x20) - 'a' + 10);
		else
			break;
		x = x << 4 | d;
	}
	if (!nd)
		return false;
	*value = x;
	return true;
}

void falcon_text_pick(const char *reply, const char *key, char out[12])
{
	const char *p = reply ? strstr(reply, key) : NULL;
	u32 i = 0;
	if (p)
		for (p += strlen(key); i < 11u && *p >= '0' && *p <= '9'; p++)
			out[i++] = *p;
	if (i == 0)
		out[i++] = '?';
	out[i] = 0;
}
