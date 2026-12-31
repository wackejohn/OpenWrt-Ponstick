/* SPDX-License-Identifier: GPL-2.0-only */
#include "plat/falcon/falcon.h"
#include "omcid_vlan.h"
#include "omcid_qos.h"     /* omcid_omcc_mask(ctx) */
#include "omcid_uni.h"     /* omci_api_uni_portmap_init */
#include "omcid_mcast.h"   /* the ANI exception meter (the multicast group owns its state: ME 309/65531 rate updates) */
#include "omcid_persona.h" /* a failed driver request marks the RESOURCE REFUSAL's cause */
#include "omcid_oltreq.h"
#include "str/str.h"
#include <string.h>

/* ================================================================================================= ioctls */
int omci_api_issue_fd(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	static u32 none;   /* the per-device seams copy `size` bytes from data: never hand them NULL (FWD_TABLES_CLEANUP) */
	if (ctx && ctx->plat && ctx->plat->dev_issue_fd) {
		int rc = ctx->plat->dev_issue_fd(ctx, fd, cmd, data, size);
		if (rc < 0)
			omcid_resource_mark(OMCID_RES_DRIVER);
		return rc;
	}
	if (!data)
		data = &none;
	if (fd == OMCID_FD_OPTIC || fd == OMCID_FD_OPTIC_EV)
		return omci_api_issue_optic(ctx, cmd, data, size);
	return omci_api_issue(ctx, cmd, data, size);
}

int omci_api_event_start(struct omci_ctx *ctx)
{
	u32 mask = OMCID_EVENT_MASK, mt = 0xffffffffu, one = 1;
	(void)omci_api_issue_fd(ctx, OMCID_FD_ONU_EV, OMCID_IOC_EVENT_ENABLE, &mask, 4);
	(void)omci_api_issue_fd(ctx, OMCID_FD_ONU_EV, OMCID_IOC_GPE_OMCI_MT_ENABLE_SET, &mt, 4);
	if (omci_api_issue_fd(ctx, OMCID_FD_OPTIC_EV, OMCID_IOC_OPTIC_EVENT_SET, &one, 4))
		return -1;
	return 0;
}

int plat_begin(struct plat *p, bool *stopped)
{
	struct omci_ctx *ctx = p->ctx;
	u32 cap[7], gtc[15];
	memset(cap, 0, sizeof cap);
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_CAPABILITY_GET, cap, 28))
		return PLAT_FAILED;   /* "Can't retrieve driver's capabilities" */
	memcpy(p->cap, cap, sizeof cap);
	if (omci_api_uni_portmap_init(ctx))
		return PLAT_FAILED;   /* "LAN portmap get failed" + "Can't retrieve ONU LAN mapping" */
	memset(gtc, 0, sizeof gtc);
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GTC_CFG_GET, gtc, 58))
		return PLAT_FAILED;   /* "Can't retrieve PLOAM emerg stop state" */
	*stopped = gtc[11] != 0;
	if (omci_api_event_start(ctx))
		return PLAT_FAILED;   /* "Can't start event handling" */
	omci_api_mapper_reset(ctx);           /* no ioctl */
	return 0;
}

/* the driver keeps every AR = 0 Download Section itself and publishes each window in /proc/driver/onu/gpe_omci_dl_data; it keeps the
 * flag across omcid restarts, so off is said as well */
int plat_sections_keep(struct plat *p, bool keep)
{
	char tm[32];
	memset(tm, 0, sizeof tm);
	strlcpy(tm, keep ? "omci_download_enable=1" : "omci_download_enable=0", sizeof tm);
	return falcon_said(omci_api_issue_fd(p->ctx, OMCID_FD_ONU_EV, OMCID_IOC_ONU_TEST_MODE_SET, tm, sizeof tm));
}

int omci_api_start_resume(struct omci_ctx *ctx)
{
	int rc = omci_api_ani_exception_meter_adopt(ctx);
	if (rc)
		return rc == -3 ? 3 : rc;
	return omci_api_sce_common_ip_handling(ctx, (u8)((omcid_omcc_mask(ctx) & 0x300u) == 0));
}

/* every step's struct contents as the vendor's daemon issues them. Returns 0 or the failing step's result */
static int start(struct plat *p, struct plat_started *st)
{
	struct omci_ctx *ctx = p->ctx;
	static const u32 exq[6][3] = { { 15, 180, 1 }, { 19, 176, 0 }, { 28, 176, 0 }, { 0, 176, 0 }, { 22, 181, 1 },
				       { 21, 176, 0 } };
	u32 fw[2], le, ll[13], ex[5], q[16], port[6];
	int rc;

	memset(st, 0, sizeof *st);
	fw[0] = fw[1] = 0;
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_SCE_VERSION_GET, fw, 8))
		return -1;                                   /* "Can't retrieve firmware version" */
	le = 0;
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_ONU_LINE_ENABLE_GET, &le, 4) == 0 && le == 1)
		return omci_api_start_resume(ctx);
	for (u32 i = 0; i < 13; i++)
		ll[i] = 1;
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_LL_MODULES_ENABLE, ll, 52);
	if (rc)
		return rc;
	if (p->before_line)
		p->before_line(p, st);
	le = 1;
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_ONU_LINE_ENABLE_SET, &le, 4);
	if (rc)
		return rc;
	st->line_on = true;
	st->line_ms = p->now_ms ? p->now_ms() : 0;
	for (u32 i = 0; i < 6; i++) {
		ex[0] = exq[i][0]; ex[1] = exq[i][1]; ex[2] = exq[i][2]; ex[3] = 0; ex[4] = 0;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EXC_QUEUE_CFG_SET, ex, 20);
		if (rc)
			return rc;
	}
	memset(q, 0, sizeof q);   /* stock reuses one stack struct (uninitialised the first time); the driver reads w0 */
	for (u32 i = 0; i < 8; i++) {
		q[0] = 160 + i;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_QUEUE_CFG_GET, q, 64);
		if (rc)
			return rc;   /* "Egress queue %u cfg get failed" */
		q[3] = 0; q[5] = 0; q[4] = 0;
		q[7] = 40;
		q[6] = 128; q[8] = 128; q[9] = 128; q[10] = 128; q[11] = 128; q[12] = 128;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_QUEUE_CFG_SET, q, 64);
		if (rc)
			return rc;   /* "Egress queue %u cfg set failed" */
	}
	memset(port, 0, sizeof port);
	port[0] = 68;
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_PORT_CFG_GET, port, 24);
	if (rc)
		return rc;
	port[2] = port[3] = port[4] = port[5] = 128;
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_PORT_CFG_SET, port, 24);
	if (rc)
		return rc;
	for (u32 i = 0; i < 8; i++) {
		q[0] = 176 + i;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_QUEUE_CFG_GET, q, 64);
		if (rc)
			return rc;
		q[3] = 512;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_QUEUE_CFG_SET, q, 64);
		if (rc)
			return rc;
	}
	rc = omci_api_ani_exception_meter_create(ctx);
	if (rc)
		return rc == -3 ? 3 : rc;
	return omci_api_sce_common_ip_handling(ctx, (u8)((omcid_omcc_mask(ctx) & 0x300u) == 0));
}

int plat_start(struct plat *p, struct plat_started *st)
{
	const int rc = start(p, st);
	if (rc != 0)
		omcid_oltreq_log(OMCID_LOG_ERR, "[omcid] the driver refused a step of the start (%d)", rc);
	return falcon_said(rc);
}

int omci_api_mib_destroy_tail(struct omci_ctx *ctx)
{
	u32 sce[44];
	int rc;
	omci_api_bp_limits_gone(ctx);        /* (nothing to ask for where the ports' own ends did it) */
	(void)omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_FWD_TABLES_CLEANUP, NULL, 0);
	rc = omci_api_ani_exception_meter_reset(ctx);
	if (rc != 0 && rc != 4)
		return -13;          /* "DRV ERR(%d) ANI exception meter reset failed" */
	memset(sce, 0, sizeof sce);
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sce, OMCID_SCE_CONSTANTS_SIZE);
	if (rc == 0 && sce[30] != 0) {
		u32 mid = sce[29] & 0xffu;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_METER_DELETE, &mid, 4);
		if (rc == 0) {
			sce[29] = 0;
			sce[30] = 0;
			rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sce,
					       OMCID_SCE_CONSTANTS_SIZE);
		}
	}
	if (rc != 0 && rc != 4)
		return -13;          /* "DRV ERR(%d) UXC meter delete failed" */
	return 0;
}
