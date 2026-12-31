/* SPDX-License-Identifier: GPL-2.0-only */
/* plan_room.c — the room a plan is made in, and the plan as one line of JSON. One table of fields drives the writer and the reader:
 * what is not in it is neither written nor read. PURE */
#include "plat_plan.h"
#include "json/json.h"
#include "str/str.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void plan_room_start(struct plan_room *r)
{
	memset(r, 0, sizeof *r);
	r->p.end = r->end;
	r->p.bridge = r->bridge;
	r->p.svc = r->svc;
	r->p.gem = r->gem;
	r->p.tcont = r->tcont;
	r->p.queue = r->queue;
	r->p.vset = r->vset;
}

void *plan_take(struct plan_room *r, void *list, u32 *n, u32 cap, u32 size)
{
	u8 *e = (u8 *)list + (size_t)*n * size;
	if (*n >= cap) {
		r->p.unsaid |= PLAT_UNSAID_ROOM;
		return NULL;
	}
	memset(e, 0, size);
	(*n)++;
	return e;
}

/* ---- the fields ---- */
enum { T_KEY, T_BOOL, T_U8, T_U16, T_U32, T_PRIO, T_ADDR, T_OBJ, T_ARR, T_LIST };   /* PRIO: 64 digits. ADDR: a MAC's 12. ARR: in the struct; LIST: in the room */
struct fld {
	const char *name;
	u8 t, et;                                               /* et: an ARR's or LIST's elements */
	u16 off, noff, size, cap;                               /* noff: its count (u32); size: an element; cap: an ARR's */
	const struct fld *sub;                                  /* an object's fields, name NULL behind the last */
};
#define F(s, f, ty)              { .name = #f, .t = ty, .off = offsetof(struct s, f) }
#define OBJ(s, f, sb)            { .name = #f, .t = T_OBJ, .off = offsetof(struct s, f), .sub = sb }
#define ARR(s, f, cnt, ty, sb)   { .name = #f, .t = T_ARR, .et = ty, .off = offsetof(struct s, f), .noff = offsetof(struct s, cnt), \
				   .size = sizeof(((struct s *)0)->f[0]), .cap = ARRAY_LEN(((struct s *)0)->f), .sub = sb }
#define LIST(s, f, cnt, ty, sb)  { .name = #f, .t = T_LIST, .et = ty, .off = offsetof(struct s, f), .noff = offsetof(struct s, cnt), \
				   .size = sizeof(((struct s *)0)->f[0]), .sub = sb }
static const struct fld f_filter[] = { F(plat_filter, untagged, T_BOOL), F(plat_filter, tagged, T_U8), F(plat_filter, mask, T_U16),
				       ARR(plat_filter, tci, n, T_U16, NULL), { 0 } };
static const struct fld f_mac[] = { F(plat_mac, addr, T_ADDR), F(plat_mac, source, T_BOOL), F(plat_mac, drop, T_BOOL), { 0 } };
static const struct fld f_limit[] = { F(plat_limit, rate, T_U32), F(plat_limit, peak, T_U32), F(plat_limit, burst, T_U32), F(plat_limit, peak_burst, T_U32), { 0 } };
static const struct fld f_shed[] = { F(plat_shed, from, T_U32), F(plat_shed, all, T_U32), F(plat_shed, chance, T_U16), { 0 } };
static const struct fld f_is[] = { F(plat_tag_is, vid, T_U16), F(plat_tag_is, tpid, T_U16), F(plat_tag_is, pcp, T_U8), F(plat_tag_is, de, T_U8), { 0 } };
static const struct fld f_put[] = { F(plat_tag_put, vid_from, T_U8), F(plat_tag_put, vid, T_U16), F(plat_tag_put, tpid_from, T_U8), F(plat_tag_put, tpid, T_U16),
				    F(plat_tag_put, pcp_from, T_U8), F(plat_tag_put, pcp, T_U8), F(plat_tag_put, de_from, T_U8), F(plat_tag_put, de, T_U8), { 0 } };
static const struct fld f_rule[] = { ARR(plat_vrule, is, tags, T_OBJ, f_is), ARR(plat_vrule, eth, neth, T_U16, NULL), F(plat_vrule, drop, T_BOOL),
				     F(plat_vrule, pop, T_U8), ARR(plat_vrule, put, push, T_OBJ, f_put), { 0 } };
static const struct fld f_vset[] = { F(plat_vset, key, T_KEY), F(plat_vset, dscp_prio, T_PRIO), LIST(plat_vset, r, n, T_OBJ, f_rule), { 0 } };
static const struct fld f_end[] = { F(plat_end, key, T_KEY), F(plat_end, bridge, T_KEY), F(plat_end, vup, T_KEY), F(plat_end, vdown, T_KEY), F(plat_end, vup_join, T_KEY), F(plat_end, vdown_tv, T_KEY),
				    OBJ(plat_end, fup, f_filter), OBJ(plat_end, fdown, f_filter), F(plat_end, drop, T_U16), LIST(plat_end, mac, nmac, T_OBJ, f_mac),
				    F(plat_end, learn, T_BOOL), F(plat_end, mac_limit, T_U16), { 0 } };
static const struct fld f_bridge[] = { F(plat_bridge, key, T_KEY), F(plat_bridge, flood_unknown, T_BOOL), F(plat_bridge, aging_s, T_U32),
				       LIST(plat_bridge, own, nown, T_U16, NULL), { 0 } };
static const struct fld f_svc[] = { F(plat_service, key, T_KEY), F(plat_service, bridge, T_KEY), OBJ(plat_service, fup, f_filter), OBJ(plat_service, fdown, f_filter),
				    F(plat_service, drop, T_U16), LIST(plat_service, mac, nmac, T_OBJ, f_mac),
				    F(plat_service, learn, T_BOOL), F(plat_service, mac_limit, T_U16),
				    { .name = "gem_up", .t = T_ARR, .et = T_KEY, .off = offsetof(struct plat_service, gem_up), .size = sizeof(plat_key), .cap = 0 /* always 8 */ },
				    F(plat_service, untagged_prio, T_U8), F(plat_service, by_dscp, T_BOOL), F(plat_service, dscp_prio, T_PRIO),
				    LIST(plat_service, gem_down, ngem_down, T_KEY, NULL), { 0 } };
static const struct fld f_gem[] = { F(plat_gem, key, T_KEY), F(plat_gem, id, T_U16), F(plat_gem, up, T_BOOL), F(plat_gem, down, T_BOOL), F(plat_gem, multicast, T_BOOL),
				    F(plat_gem, vup, T_KEY), F(plat_gem, vdown, T_KEY), F(plat_gem, queue_up, T_KEY), F(plat_gem, queue_down, T_KEY),
				    OBJ(plat_gem, lup, f_limit), OBJ(plat_gem, ldown, f_limit), F(plat_gem, key_ring, T_U8), { 0 } };
static const struct fld f_tcont[] = { F(plat_tcont, key, T_KEY), F(plat_tcont, alloc_id, T_U16), F(plat_tcont, weighted, T_BOOL), { 0 } };
static const struct fld f_queue[] = { F(plat_queue, key, T_KEY), F(plat_queue, tcont, T_KEY), F(plat_queue, prio, T_U16), F(plat_queue, weight, T_U8),
				      OBJ(plat_queue, green, f_shed), OBJ(plat_queue, yellow, f_shed), F(plat_queue, average, T_U8), { 0 } };
static const struct fld f_plan[] = { F(plat_plan, number, T_U32), F(plat_plan, unsaid, T_U32), F(plat_plan, pon, T_U8), F(plat_plan, gem_payload_max, T_U16),
				     LIST(plat_plan, end, nend, T_OBJ, f_end), LIST(plat_plan, bridge, nbridge, T_OBJ, f_bridge),
				     LIST(plat_plan, svc, nsvc, T_OBJ, f_svc), LIST(plat_plan, gem, ngem, T_OBJ, f_gem), LIST(plat_plan, tcont, ntcont, T_OBJ, f_tcont),
				     LIST(plat_plan, queue, nqueue, T_OBJ, f_queue), LIST(plat_plan, vset, nvset, T_OBJ, f_vset), { 0 } };
static const char *const g_kind[PLAT_K_N] = { NULL, "router", "self", "management", "bridge", "service", "gem", "tcont", "queue", "vup", "vdown" };

/* ---- a key ---- */
char *plan_key_text(plat_key k, char out[PLAN_KEY_TEXT])
{
	if (k == PLAT_NO_KEY || plat_key_kind(k) >= PLAT_K_N)
		snprintf(out, PLAN_KEY_TEXT, "null");
	else
		snprintf(out, PLAN_KEY_TEXT, "%s/%u/0x%04x#%u", g_kind[plat_key_kind(k)], (unsigned)(k >> 16 & 0xffffu), (unsigned)(k & 0xffffu),
			 (unsigned)(k >> 32 & 0xffffffu));
	return out;
}

bool plan_key_read(const char *t, plat_key *k)
{
	char b[PLAN_KEY_TEXT], *cls, *num, *e;
	u32 c;
	if (strlcpy(b, t, sizeof b) >= sizeof b || !(cls = strchr(b, '/')) || !(num = strchr(b, '#')))
		return false;
	*cls++ = 0;
	c = (u32)strtoul(cls, &e, 10);
	for (u32 i = 1; i < PLAT_K_N && *e == '/'; i++)
		if (str_eq(b, g_kind[i])) {
			*k = PLAT_KEY(i, strtoul(num + 1, NULL, 10), c & 0xffffu, strtoul(e + 1, NULL, 16) & 0xffffu);
			return true;
		}
	return false;
}

/* ---- the writer ---- */
static void w_obj(strbuf *s, const struct fld *f, const u8 *o);
static void w_val(strbuf *s, u8 t, const struct fld *sub, const u8 *v)
{
	switch (t) {
	case T_KEY: {
		char k[PLAN_KEY_TEXT];
		(void)plan_key_text(*(const plat_key *)(const void *)v, k);
		sb_printf(s, *k == 'n' ? "%s" : "\"%s\"", k);
		break;
	}
	case T_BOOL: sb_puts(s, *(const bool *)(const void *)v ? "true" : "false"); break;
	case T_U8:   sb_putu(s, *v); break;
	case T_U16:  sb_putu(s, *(const u16 *)(const void *)v); break;
	case T_U32:  sb_putu(s, *(const u32 *)(const void *)v); break;
	case T_PRIO:
		sb_putc(s, '"');
		for (u32 i = 0; i < 64; i++)
			sb_putc(s, (char)('0' + (v[i] & 7u)));
		sb_putc(s, '"');
		break;
	case T_ADDR:
		sb_putc(s, '"');
		sb_puthex(s, v, 6);
		sb_putc(s, '"');
		break;
	default:     w_obj(s, sub, v); break;
	}
}
static void w_obj(strbuf *s, const struct fld *f, const u8 *o)
{
	for (char c = '{'; f->name; f++, c = ',') {
		sb_printf(s, "%c\"%s\":", c, f->name);
		if (f->t == T_ARR || f->t == T_LIST) {
			const u8 *e = f->t == T_ARR ? o + f->off : *(const u8 *const *)(const void *)(o + f->off);
			u32 n = f->t == T_ARR && !f->cap ? 8u : *(const u32 *)(const void *)(o + f->noff);
			sb_putc(s, '[');
			for (u32 i = 0; i < n; i++) {
				if (i)
					sb_putc(s, ',');
				w_val(s, f->et, f->sub, e + (size_t)i * f->size);
			}
			sb_putc(s, ']');
		} else {
			w_val(s, f->t, f->sub, o + f->off);
		}
	}
	sb_putc(s, '}');
}

int plan_write(const struct plat_plan *p, char *buf, u32 cap)
{
	strbuf s;
	sb_init(&s, buf, cap);
	sb_printf(&s, "{\"version\":%u,\"plan\":", PLAT_PLAN_VERSION);
	w_obj(&s, f_plan, (const u8 *)p);
	sb_putc(&s, '}');
	return sb_ok(&s) ? (int)s.len : -1;
}

/* ---- the reader ---- */
static bool r_obj(struct plan_room *r, const struct fld *f, struct jv v, u8 *o);
static bool r_val(struct plan_room *r, u8 t, const struct fld *sub, struct jv v, u8 *o)
{
	static const u32 most[] = { [T_U8] = 0xff, [T_U16] = 0xffff, [T_U32] = 0xffffffffu };
	char b[65];
	s64 x;
	switch (t) {
	case T_KEY:
		if (jv_is_null(v))
			return true;                    /* (PLAT_NO_KEY: the room is zeroed) */
		return jv_str(v, b, sizeof b) && plan_key_read(b, (plat_key *)(void *)o);
	case T_BOOL:
		return jv_bool(v, (bool *)(void *)o);
	case T_U8: case T_U16: case T_U32:
		if (!jv_s64(v, &x) || x < 0 || x > (s64)most[t])
			return false;
		if (t == T_U8)
			*o = (u8)x;
		else if (t == T_U16)
			*(u16 *)(void *)o = (u16)x;
		else
			*(u32 *)(void *)o = (u32)x;
		return true;
	case T_PRIO:
		if (!jv_str(v, b, sizeof b) || strlen(b) != 64 || strspn(b, "01234567") != 64)
			return false;
		for (u32 i = 0; i < 64; i++)
			o[i] = (u8)(b[i] - '0');
		return true;
	case T_ADDR:
		if (!jv_str(v, b, sizeof b) || strlen(b) != 12)
			return false;
		for (u32 i = 0; i < 6; i++) {
			int h = hex_digit(b[2 * i]), l = hex_digit(b[2 * i + 1]);
			if (h < 0 || l < 0)
				return false;
			o[i] = (u8)(h << 4 | l);
		}
		return true;
	default:
		return r_obj(r, sub, v, o);
	}
}

/* the room of a list, by what its elements are: its base, *n its fill, *cap */
static u8 *pool(struct plan_room *r, const struct fld *f, u32 **n, u32 *cap)
{
#define P(sb, arr, cnt, c) if (f->sub == (sb)) { *n = &(cnt); *cap = (c); return (u8 *)(arr); }
	P(f_end, r->end, r->p.nend, PLAN_ENDS)
	P(f_bridge, r->bridge, r->p.nbridge, PLAN_BRIDGES)
	P(f_svc, r->svc, r->p.nsvc, PLAN_SVCS)
	P(f_gem, r->gem, r->p.ngem, PLAN_GEMS)
	P(f_tcont, r->tcont, r->p.ntcont, PLAN_TCONTS)
	P(f_queue, r->queue, r->p.nqueue, PLAN_QUEUES)
	P(f_vset, r->vset, r->p.nvset, PLAN_VSETS)
	P(f_rule, r->rule, r->nrule, PLAN_RULES)
	P(f_mac, r->mac, r->nmac, PLAN_MACS)
#undef P
	*n = f->et == T_KEY ? &r->ngkey : &r->nvid;
	*cap = f->et == T_KEY ? PLAN_KEYS : PLAN_VIDS;
	return f->et == T_KEY ? (u8 *)r->gkey : (u8 *)r->vid;
}

/* a list of numbers gets its place in the room, and o leads to it. One that is there already is not kept twice: every bridge names the
 * same VLANs, and a plan has to fit into any other room as well as into the one it was built in */
static bool numbers_put(struct plan_room *r, const struct fld *f, const u8 *from, u32 n, u8 *o)
{
	u32 cap, *used, at = 0;
	u8 *base = pool(r, f, &used, &cap);
	while (n && at + n <= *used && memcmp(base + (size_t)at * f->size, from, (size_t)n * f->size))
		at++;
	if (at + n > *used) {
		at = *used;
		for (u32 i = 0; i < n; i++) {
			u8 *e = plan_take(r, base, used, cap, f->size);
			if (!e)
				return false;
			memcpy(e, from + (size_t)i * f->size, f->size);
		}
	}
	*(const void **)(void *)(o + f->off) = base + (size_t)at * f->size;
	*(u32 *)(void *)(o + f->noff) = n;
	return true;
}

static bool r_obj(struct plan_room *r, const struct fld *f, struct jv v, u8 *o)
{
	if (!jv_is(v, '{'))
		return false;
	for (; f->name; f++) {
		struct jv m, e;
		struct jit it;
		u32 n = 0;
		if (!jv_get(v, f->name, &m))
			return false;
		if (f->t != T_ARR && f->t != T_LIST) {
			if (!r_val(r, f->t, f->sub, m, o + f->off))
				return false;
			continue;
		}
		if (!jv_is(m, '[') || !jit_start(m, &it))
			return false;
		if (f->t == T_LIST && !f->sub) {
			static _Alignas(plat_key) u8 list[PLAN_KEYS * sizeof(plat_key)];
			memset(list, 0, sizeof list);
			for (; jit_next(&it, NULL, &e); n++)
				if ((n + 1u) * f->size > sizeof list || !r_val(r, f->et, NULL, e, list + (size_t)n * f->size))
					return false;
			if (!numbers_put(r, f, list, n, o))
				return false;
			continue;
		}
		if (f->t == T_LIST) {
			u32 cap, *used;
			u8 *base = pool(r, f, &used, &cap);
			*(const void **)(void *)(o + f->off) = base + (size_t)*used * f->size;
			for (; jit_next(&it, NULL, &e); n++) {
				u8 *at = plan_take(r, base, used, cap, f->size);
				if (!at || !r_val(r, f->et, f->sub, e, at))
					return false;
			}
		} else {
			for (; jit_next(&it, NULL, &e); n++)
				if (n >= (f->cap ? f->cap : 8u) || !r_val(r, f->et, f->sub, e, o + f->off + (size_t)n * f->size))
					return false;
			if (!f->cap) {
				if (n != 8)
					return false;
				continue;
			}
		}
		*(u32 *)(void *)(o + f->noff) = n;
	}
	return true;
}

/* ---- its objects ---- */
/* the plan's lists: that of the kind, or the k-th */
static const struct fld *list_of(u32 kind, u32 k)
{
	static const struct fld *const of[PLAT_K_N] = { [PLAT_K_ROUTER] = f_end, [PLAT_K_SELF] = f_end, [PLAT_K_MANAGEMENT] = f_end, [PLAT_K_BRIDGE] = f_bridge,
		[PLAT_K_SERVICE] = f_svc, [PLAT_K_GEM] = f_gem, [PLAT_K_TCONT] = f_tcont, [PLAT_K_QUEUE] = f_queue, [PLAT_K_VUP] = f_vset, [PLAT_K_VDOWN] = f_vset };
	for (const struct fld *f = f_plan; f->name; f++)
		if (f->t == T_LIST && (kind ? kind < PLAT_K_N && f->sub == of[kind] : !k--))
			return f;
	return NULL;
}
static u32 count(const struct plat_plan *p, const struct fld *l) { return *(const u32 *)(const void *)((const u8 *)p + l->noff); }
static const u8 *elem(const struct plat_plan *p, const struct fld *l, u32 i)
{
	return *(const u8 *const *)(const void *)((const u8 *)p + l->off) + (size_t)i * l->size;
}

const void *plan_object(const struct plat_plan *p, u32 i, plat_key *key)
{
	const struct fld *l;
	for (u32 k = 0; (l = list_of(0, k)) != NULL; k++) {
		if (i < count(p, l)) {
			const u8 *o = elem(p, l, i);
			memcpy(key, o, sizeof *key);            /* (every object begins with its key) */
			return o;
		}
		i -= count(p, l);
	}
	return NULL;
}

static const u8 *find(const struct plat_plan *p, plat_key key, const struct fld **l, u32 *at)
{
	*l = key == PLAT_NO_KEY ? NULL : list_of(plat_key_kind(key), 0);
	for (*at = 0; *l && *at < count(p, *l); (*at)++) {
		const u8 *o = elem(p, *l, *at);
		if (!memcmp(o, &key, sizeof key))
			return o;
	}
	return NULL;
}

const void *plan_find(const struct plat_plan *p, plat_key key)
{
	const struct fld *l;
	u32 at;
	return find(p, key, &l, &at);
}

static bool same(const struct fld *f, const u8 *a, const u8 *b)
{
	static const u8 size[] = { [T_KEY] = 8, [T_BOOL] = 1, [T_U8] = 1, [T_U16] = 2, [T_U32] = 4, [T_PRIO] = 64, [T_ADDR] = 6 };
	for (; f->name; f++) {
		const u8 *x = a + f->off, *y = b + f->off;
		const bool many = f->t == T_ARR || f->t == T_LIST;
		const u8 t = many ? f->et : f->t;
		u32 n = 1;
		if (many) {
			n = f->t == T_ARR && !f->cap ? 8u : *(const u32 *)(const void *)(a + f->noff);
			if ((f->t == T_LIST || f->cap) && n != *(const u32 *)(const void *)(b + f->noff))
				return false;
		}
		if (f->t == T_LIST) {
			x = *(const u8 *const *)(const void *)x;
			y = *(const u8 *const *)(const void *)y;
		}
		for (u32 i = 0; i < n; i++, x += f->size, y += f->size)
			if (t == T_OBJ ? !same(f->sub, x, y) : memcmp(x, y, size[t]) != 0)
				return false;
	}
	return true;
}

bool plan_same(plat_key key, const void *a, const void *b) { return same(list_of(plat_key_kind(key), 0)->sub, a, b); }
bool plan_equal(const struct plat_plan *a, const struct plat_plan *b) { return same(f_plan + 1, (const u8 *)a, (const u8 *)b); }   /* (its first field is the number) */

/* o has a's bytes; its lists get a place of their own in the room */
static bool lists_copy(struct plan_room *r, const struct fld *f, const u8 *a, u8 *o)
{
	for (; f->name; f++) {
		u32 cap, *used, n;
		const u8 *from;
		u8 *base;
		if (f->t != T_LIST)
			continue;
		n = *(const u32 *)(const void *)(a + f->noff);
		from = *(const u8 *const *)(const void *)(a + f->off);
		if (!f->sub) {
			if (!numbers_put(r, f, from, n, o))
				return false;
			continue;
		}
		base = pool(r, f, &used, &cap);
		if (&r->p == (void *)o)
			*used = 0;                              /* (the counts of the plan's own lists came with its bytes) */
		*(const void **)(void *)(o + f->off) = base + (size_t)*used * f->size;
		for (u32 i = 0; i < n; i++, from += f->size) {
			u8 *at = plan_take(r, base, used, cap, f->size);
			if (!at)
				return false;
			memcpy(at, from, f->size);
			if (!lists_copy(r, f->sub, from, at))
				return false;
		}
	}
	return true;
}

bool plan_copy(struct plan_room *to, const struct plat_plan *from)
{
	plan_room_start(to);
	to->p = *from;
	if (lists_copy(to, f_plan, (const u8 *)from, (u8 *)&to->p))
		return true;
	plan_room_start(to);
	return false;
}

void plan_drop(struct plan_room *r, plat_key key)
{
	const struct fld *l;
	u32 at, *n, cap;
	u8 *base;
	if (!find(&r->p, key, &l, &at))
		return;
	base = pool(r, l, &n, &cap);
	(*n)--;
	memmove(base + (size_t)at * l->size, base + (size_t)(at + 1) * l->size, (size_t)(*n - at) * l->size);
}

/* what the reader's types do not hold: a rule copies only from tags it matched */
static bool rule_ok(const struct plat_vrule *v)
{
	bool ok = v->tags <= 2 && v->pop <= v->tags;
	for (u32 i = 0; i < v->push && ok; i++) {
		const struct plat_tag_put *t = &v->put[i];
		const u8 from[4] = { t->vid_from, t->tpid_from, t->de_from, t->pcp_from };
		for (u32 k = 0; k < 4; k++)
			ok = ok && (from[k] <= v->tags || (k == 3 && from[k] == PLAT_FROM_DSCP));
	}
	return ok;
}

int plan_read(struct plan_room *r, const char *text, u32 len)
{
	struct jv doc = jv_at(text, text + len), p;
	plan_room_start(r);
	if (!doc.n || jv_get_s64(doc, "version", 0) != (s64)PLAT_PLAN_VERSION || !jv_get(doc, "plan", &p) || !r_obj(r, f_plan, p, (u8 *)&r->p))
		return -1;
	for (u32 i = 0; i < r->nrule; i++)
		if (!rule_ok(&r->rule[i]))
			return -1;
	return 0;
}
