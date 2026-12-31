/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_lct.h"
#include "omcid_qos.h"
#include "omcid_table.h"
#include "omcid_uni.h"
#include "base/base.h"
#include <string.h>

/* ================================================================================================ ME 83 == */
static int lct_related_prop_set(struct mib *mib, const struct me *me, u32 set, u32 clear)
{
	static const u16 opt_class[] = { 264, 290 };
	struct me *x = mib_me_find(mib, 329, me->instance);
	if (!x)
		x = mib_me_find(mib, 11, me->instance);
	if (!x)
		return -1;
	x->flags = (x->flags | set) & ~clear;
	for (u32 i = 0; i < ARRAY_LEN(opt_class); i++) {
		x = mib_me_find(mib, opt_class[i], me->instance);
		if (x)
			x->flags = (x->flags | set) & ~clear;
	}
	return 0;
}

/* default_me_validate on this class: attribute 1 is a UINT with max 1 (DATA: its descriptor) — 0 unlocked / 1 locked;
 * anything else fails attribute 1. */
static enum omci_result lct_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	(void)mib; (void)me;
	if (data[0] > 1)
		*exec_mask |= 0x8000u;
	return OMCI_MR_OK;
}

/* me_init: the PPTP of this instance must exist (find error -> returned); when it is hidden the VEIP of this
 * instance must exist instead (-16) and the VEIPs are counted, else the PPTPs — the VISIBLE ones (the walk's test:
 * flags bit 0 clear); two or more -> this port's UNI is hidden from the OLT (related_prop_set(set = hidden)); then the
 * driver legs (create; "API ERR(%d) LCT UNI create failed" -> -13) and me_data_write of the one-byte image (the template's
 * first byte, else 0) with every attribute: validate + update (unlocked -> the exception bits set). */
static enum omci_result lct_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	u8 img[OMCID_ME_DATA_MAX];
	u16 walk_class = 11;
	u32 visible = 0;
	struct me *p = mib_me_find(mib, 11, me->instance);
	if (!p)
		return OMCI_MR_PROC_ERR;
	if (p->flags & OMCID_ME_F_HIDDEN) {
		if (!mib_me_find(mib, 329, me->instance))
			return OMCI_MR_PROC_ERR;
		walk_class = 329;
	}
	for (p = mib_me_next(mib, walk_class, NULL); p; p = mib_me_next(mib, walk_class, p))
		if (!(p->flags & OMCID_ME_F_HIDDEN))
			visible++;
	if (visible >= 2 && lct_related_prop_set(mib, me, OMCID_ME_F_HIDDEN, 0) != 0)
		return OMCI_MR_PROC_ERR;
	memset(img, 0, sizeof img);
	img[0] = init_data ? init_data[0] : 0;
	if (omci_api_pptp_lct_uni_create(ctx, me->instance) != 0)
		return OMCI_MR_PROC_ERR;
	return mib_me_default_init(ctx, mib, me, img);
}

static enum omci_result lct_update_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	u16 held;
	if (!(mask & 0x8000u))
		return OMCI_MR_OK;
	held = omcid_me_hold(mib, me, nd[0] == 1 ? 0x8000u : 0);
	return omci_api_pptp_lct_uni_update(ctx, me->instance, held ? 0 : nd[0]) != 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

static void lct_shutdown_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	if (omci_api_pptp_lct_uni_destroy(ctx, me->instance) != 0)
		return;
	if (me->flags & OMCI_ME_F_INITIALIZED)
		(void)lct_related_prop_set(mib, me, 0, OMCID_ME_F_HIDDEN);
}

static const struct me_attr lct_attrs[] = {
	{ 1, 1, 0, 1, 1, "Administrative state" },
};

static const struct me_class me_pptp_lct = {
	.class_id = 83, .name = "Physical path termination point LCT UNI",
	.attrs = lct_attrs, .nattr = (u8)ARRAY_LEN(lct_attrs), .data_size = 1,
	.validate = lct_validate,
	.actions = { [OMCI_ACT_SET] = omci_tbl_set, [OMCI_ACT_GET] = omci_generic_get },
	.init_ex = lct_init_ex, .update_ex = lct_update_ex, .shutdown_ex = lct_shutdown_ex,
};

static const struct me_class *const lct_classes[] = { &me_pptp_lct };

/* the group's maps (28 / 29) live with the UNI group's and are emptied by its reset hook */
static const struct omcid_group lct_group = { "lct", lct_classes, (u32)ARRAY_LEN(lct_classes), NULL, 0, NULL };
OMCID_GROUP(lct_group);
