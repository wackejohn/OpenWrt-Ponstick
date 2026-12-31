/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_opts.c — the daemon's command line, and the OMCC version it names. */
#include "omcid.h"
#include "omcid_equip.h"   /* the OMCC store (omcid_omcc_version_set) */
#include "omcid_config.h"  /* OMCID_OPT_*: the keys given on the command line */
#include "../common/omng_build.h" /* OMNG_BUILD_RECORD: -v's line */
#include "str/str.h"
#include <string.h>

/* ================================================================================================= options */
static const char help_text[] = "omcid, the OMCI daemon of omci-utils-ng\n";

/* the build record the daemon hands in (omcid_opts_build_record): the omci-utils-ng package's first SOURCE line */
static const char *g_build_record;

void omcid_opts_build_record(const char *rec)
{
	g_build_record = rec;
}
static const char help_opts[] =
	"\nOptions:\n"
	"-l, --log                            Specify log file\n"
	"-o, --omcc                           Select OMCC version\n"
	"-p, --config-path                    Specify custom config path\n"
	"-c, --console                        Start console\n"
	"-t, --trace-ioctl                    Trace onu driver ioctls\n"
	"-d, --debug_level <number>           Default debug level for all modules\n"
	"                                     (0 - max level .. 4 - no output)\n"
	"-i, --iop-mask                       IOP option mask\n"
	"-g, --lct-port                       Specify UNI index to be used as local debug port (1..4)\n"
	"-m, --model                          Specify ONU layout model\n"
	"-h, --help                           Print help (this message) and exit\n"
	"-v, --version                        Print version information and exit\n";   /* (%u %u = 0, 4) */

static bool scan_num(const char *s, u32 base, u32 *out)
{
	u64 v = 0;
	bool neg = false, any = false;
	while (*s == ' ' || (*s >= '\t' && *s <= '\r'))
		s++;
	if (*s == '+' || *s == '-')
		neg = *s++ == '-';
	if (base == 0) {
		if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
			base = 16;
			s += 2;
		} else if (s[0] == '0') {
			base = 8;
		} else {
			base = 10;
		}
	}
	for (;; s++) {
		u32 d;
		if (*s >= '0' && *s <= '9') d = (u32)(*s - '0');
		else if (*s >= 'a' && *s <= 'f') d = (u32)(*s - 'a' + 10);
		else if (*s >= 'A' && *s <= 'F') d = (u32)(*s - 'A' + 10);
		else break;
		if (d >= base)
			break;
		v = v * base + d;
		if (v > 0xffffffffull)
			v = 0xffffffffull;
		any = true;
	}
	if (!any)
		return false;
	*out = neg ? (u32)(0u - (u32)v) : (u32)v;
	return true;
}

static int bad(strbuf *out, const char *what, char opt)
{
	if (out)
		sb_printf(out, "[omcid] %s value for argument '-%c'\n", what, opt);
	return 1;
}

static int opt_arm(struct omcid_opts *o, char c, const char *arg, strbuf *out)
{
	u32 v = 0;
	switch (c) {
	case 'h':
		if (out) {
			sb_puts(out, help_text);
			sb_puts(out, "Usage: omcid [options]\n");
			sb_puts(out, help_opts);
		}
		return 1;
	case 'v':
		if (out) {
			if (g_build_record && *g_build_record)
				sb_printf(out, "omcid, the OMCI daemon of %s\n", g_build_record);
			else
				sb_puts(out, "omcid, the OMCI daemon of omci-utils-ng (no build record: " OMNG_BUILD_RECORD " is missing)\n");
		}
		return 1;
	case 'c':
		o->console = true;
		return 0;
	case 't':   /* DATA: slot 17 = the default arm — accepted, no effect */
	case 'm':   /* DATA: slot 10 = the default arm — its argument is consumed, nothing stored */
		if (c == 't')
			o->trace = true;
		return 0;
	case 'd':
		if (!arg) return bad(out, "Missing", c);
		if (!scan_num(arg, 10, &v)) return bad(out, "Invalid", c);
		if (v > OMCID_LOG_LEVEL_MAX) {
			if (out) sb_printf(out, "omcid: -d %u is not a level 0-%d: ignored\n", v, OMCID_LOG_LEVEL_MAX);
			o->given |= OMCID_OPT_D;
			return 0;
		}
		o->dbg_level = (int)v;
		o->given |= OMCID_OPT_D;
		return 0;
	case 'l':
		if (!arg) return bad(out, "Missing", c);
		if (!*arg) return bad(out, "Invalid", c);
		o->log_path = arg;
		o->given |= OMCID_OPT_L;
		return 0;
	case 'o':
		if (!arg) return bad(out, "Missing", c);
		if (!scan_num(arg, 10, &v)) return bad(out, "Invalid", c);
		if (out) sb_printf(out, "[omcid] Use OMCC version 0x%02x\n", v);
		if (out && !omcid_omcc_known(v))
			sb_printf(out, "[omcid] OMCC version %u is not one omcid knows (128-134, 150, 160-164, 176-180): "
				     "the OLT is told 0x82\n", v);
		o->omcc = v;
		o->given |= OMCID_OPT_O;
		return 0;
	case 'p':
		if (!arg) return bad(out, "Missing", c);
		if (!*arg) return bad(out, "Invalid", c);
		o->mib_path = arg;
		o->given |= OMCID_OPT_P;
		return 0;
	case 'i':
		if (!arg) return bad(out, "Missing", c);
		if (!scan_num(arg, 0, &v)) return bad(out, "Invalid", c);
		if (out) sb_printf(out, "[omcid] Use IOP option mask 0x%08X\n", v);
		o->iop_mask = v;
		o->given |= OMCID_OPT_I;
		return 0;
	case 'g':
		if (!arg) return bad(out, "Missing", c);
		if (!scan_num(arg, 10, &v)) return bad(out, "Invalid", c);
		if (out) sb_printf(out, "[omcid] Use LAN %d as LCT debug port\n", (int)(v - 1));
		o->lct_port = (u8)v;
		o->given |= OMCID_OPT_G;
		return 0;
	default:
		return 0;
	}
}

static bool opt_has_arg(char c) { return c == 'o' || c == 'p' || c == 'l' || c == 'd' || c == 'i' || c == 'g' || c == 'm'; }

int omcid_opts_parse(struct omcid_opts *o, int argc, char *const argv[], strbuf *out)
{
	static const struct { const char *name; char c; } longs[] = {
		{ "omcc", 'o' }, { "config-path", 'p' }, { "help", 'h' }, { "version", 'v' }, { "console", 'c' },
		{ "trace-ioctl", 't' }, { "log", 'l' }, { "debug_level", 'd' }, { "iop-mask", 'i' }, { "lct-port", 'g' },
		{ "model", 'm' },
	};
	memset(o, 0, sizeof *o);
	o->lct_port = 0xFF;
	o->dbg_level = -1;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!a || a[0] != '-' || !a[1])
			continue;
		if (a[1] == '-') {
			const char *nm = a + 2, *eq;
			char c = 0;
			u32 nl;
			if (!*nm)
				break;   /* "--": end of options */
			eq = strchr(nm, '=');
			nl = eq ? (u32)(eq - nm) : (u32)strlen(nm);
			for (u32 k = 0; k < ARRAY_LEN(longs); k++)
				if (strlen(longs[k].name) == nl && memcmp(longs[k].name, nm, nl) == 0)
					c = longs[k].c;
			if (!c) {
				if (out) sb_printf(out, "omcid: unrecognized option '%s'\n", a);
				continue;
			}
			if (opt_has_arg(c)) {
				const char *arg = eq ? eq + 1 : (i + 1 < argc ? argv[++i] : NULL);
				if (opt_arm(o, c, arg, out))
					return 1;
			} else if (opt_arm(o, c, NULL, out)) {
				return 1;
			}
			continue;
		}
		for (const char *p = a + 1; *p; p++) {
			char c = *p;
			if (!strchr("hvopctldigm", c)) {
				if (out) sb_printf(out, "omcid: invalid option -- '%c'\n", c);
				continue;   /* getopt's '?' falls in the default arm */
			}
			if (opt_has_arg(c)) {
				const char *arg = p[1] ? p + 1 : (i + 1 < argc ? argv[++i] : NULL);
				if (!arg) {
					if (out) sb_printf(out, "omcid: option requires an argument -- '%c'\n", c);
					break;   /* getopt returns '?' (ignored) */
				}
				if (opt_arm(o, c, arg, out))
					return 1;
				break;
			}
			if (opt_arm(o, c, NULL, out))
				return 1;
		}
	}
	return 0;
}

/* ================================================================================================= OMCC version */
void omcid_omcc_set(struct omci_ctx *ctx, u32 omcc)
{
	omcid_omcc_version_set(omcc > 0xffu ? 0u : (u8)omcc);
	ctx->omcc_mask = omcid_omcc_bit();
}
