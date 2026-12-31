/* SPDX-License-Identifier: GPL-2.0-only */
/* soft_main.c — the forwarders on a command line: `plan_soft [--flows] PLAN.json`, one request a line on stdin, answered by its frames and a line
 * "." behind them:
 *     up router|self HEX       a frame of the router's port, of the module's own
 *     down GEMPORT HEX         a frame of the OLT's
 *     joinup router|self HEX   the core sends on a join
 *     group MAC                a group's address is watched from now on
 *     forget                   no address is learned, no group watched
 *     at SECONDS               the clock
 *  -> out router|self|management QUEUE HEX  ·  out gem GEMPORT PRIO QUEUE HEX  ·  cpu HEX          (QUEUE: its ME's number, - none)
 *     refused                  the line was none of these · unfolded: the flow that fits says that it did not fold
 * --flows: by the flows made from the plan, not by its stages. --count: no request; how many flows each direction has */
#include "soft.h"
#include "../plan/plat_flow.h"
#include <stdlib.h>
#include <string.h>

static struct plan_room g_room;
static struct soft g_soft;
static struct flow_room g_flow[2];                              /* up, down */
static char g_text[4u << 20];

static int unhex(const char *t, u8 *b, u32 cap)
{
	u32 n = 0;
	for (; n < cap && hex_digit(t[0]) >= 0 && hex_digit(t[1]) >= 0; t += 2)
		b[n++] = (u8)(hex_digit(t[0]) << 4 | hex_digit(t[1]));
	return *t ? -1 : (int)n;
}

static void print(void *user, const struct soft_out *o)
{
	static char t[2 * SOFT_FRAME + 64];
	(void)soft_text(user, o, t, sizeof t);
	puts(t);
}

static u32 bits(u64 v)
{
	u32 n = 0;
	for (; v; v &= v - 1)
		n++;
	return n;
}

/* a line for each direction: split, merged, and of these: outputs at most, with more than one, asking the table, leaving, DSCP, unfolded.
 * exact: entries of a chip that has no sets and no wildcard but "any": one for each tag number, Ethertype and DSCP of a match */
static void count(void)
{
	for (u32 d = 0; d < 2; d++) {
		struct flow_room *r = &g_flow[d];
		u32 split, most = 0, several = 0, table = 0, leaving = 0, groups = 0, dscp = 0, unfolded = 0, exact = 0;
		flows_fold(r, &g_room.p, d);
		split = r->n;
		flows_merge(r);
		for (u32 i = 0; i < r->n; i++) {
			const struct plat_flow *f = &r->f[i];
			bool l = false, g = false;
			for (u32 k = 0; k < f->nout; k++) {
				l = l || f->out[k].leaving;
				g = g || f->out[k].groups;
			}
			most = MAX(most, f->nout);
			several += f->nout > 1;
			table += f->needs_table;
			leaving += l;
			groups += g;
			dscp += f->m.dscp != 0;
			unfolded += f->unfolded != 0;
			exact += (f->m.tags == 0xf ? 1u : bits(f->m.tags)) * MAX(f->m.neth, 1u) * (f->m.dscp ? bits(f->m.dscp) : 1u);
		}
		printf("{\"dir\":\"%s\",\"split\":%u,\"flows\":%u,\"exact\":%u,\"outputs\":%u,\"several\":%u,\"table\":%u,\"leaving\":%u,\"groups\":%u,\"dscp\":%u,\"unfolded\":%u,\"cut\":%s}\n",
		       d ? "down" : "up", split, r->n, exact, most, several, table, leaving, groups, dscp, unfolded, r->cut ? "true" : "false");
	}
}

/* ---- a flow in words ---- */
static void tag_words(const struct plat_tag_is *t)
{
	printf(" [");
	if (t->vid == PLAT_ANY)
		printf("any");
	else
		printf("%u", t->vid);
	if (t->pcp != PLAT_ANY8)
		printf(" p%u", t->pcp);
	if (t->tpid != PLAT_ANY)
		printf(" 0x%04x", t->tpid);
	if (t->de != PLAT_ANY8)
		printf(" de%u", t->de);
	printf("]");
}

static void show(void)
{
	static const char *const from[] = { "", "outer", "inner", "dscp" };
	for (u32 d = 0; d < 2; d++)
		for (u32 i = 0; i < g_flow[d].n; i++) {
			const struct plat_flow *f = &g_flow[d].f[i];
			printf("%s %3u %s/0x%04x%s tags{", d ? "down" : "up  ", i, d ? "gem" : plat_key_kind(f->in) == PLAT_K_ROUTER ? "router" : "self",
			       (unsigned)(f->in & 0xffffu), f->join ? " join" : "");
			for (u32 n = 0; n < 4; n++)
				if (f->m.tags >> n & 1u)
					printf("%u", n);
			printf("}");
			for (u32 n = 0; n < 2 && !(f->m.tags & ((2u << n) - 1u)); n++)
				tag_words(&f->m.is[n]);
			for (u32 n = 0; n < f->m.neth; n++)
				printf(" 0x%04x", f->m.eth[n]);
			if (f->m.dscp)
				printf(" dscp:%u", bits(f->m.dscp));
			printf(" ->");
			if (f->unfolded)
				printf(" UNFOLDED %u", f->unfolded);
			else if (!f->nout)
				printf(" end");
			for (u32 k = 0; k < f->nout; k++) {
				const struct plat_flow_out *o = &f->out[k];
				printf("%s %s/0x%04x pop%u", k ? " +" : "", plat_key_kind(o->to) == PLAT_K_GEM ? "gem" : plat_key_kind(o->to) == PLAT_K_ROUTER ? "router" : "self",
				       (unsigned)(o->to & 0xffffu), o->pop);
				for (u32 n = 0; n < o->push; n++) {
					const struct plat_tag_put *t = &o->put[n].t;
					if (t->vid_from)
						printf(" push[%s", from[t->vid_from]);
					else
						printf(" push[%u", t->vid);
					if (t->pcp_from)
						printf(" p:%s]", from[t->pcp_from]);
					else
						printf(" p%u]", t->pcp);
				}
				printf("%s%s", o->leaving ? " leaving" : "", o->groups ? " groups" : "");
			}
			printf("%s%s\n", f->nlearn ? " learn" : "", f->needs_table ? " TABLE" : "");
		}
}

/* a frame of an end, of a GEM port: by the stages or by the flows */
static int go(bool flows, bool down, plat_key in, bool join, u16 id, const u8 *eth, u32 len)
{
	if (flows)
		return soft_flow(&g_soft, &g_flow[down], in, join, eth, len, print, &g_room.p);
	return down ? soft_down(&g_soft, id, join, eth, len, print, &g_room.p) : soft_up(&g_soft, in, join, eth, len, print, &g_room.p);
}

int main(int argc, char **argv)
{
	const char *opt = argc == 3 ? argv[1] : "";
	const bool flows = !strcmp(opt, "--flows");
	static char line[2 * SOFT_FRAME + 64];
	FILE *f = argc == 2 || argc == 3 ? fopen(argv[argc - 1], "rb") : NULL;
	size_t n = f ? fread(g_text, 1, sizeof g_text, f) : 0;
	if (f)
		fclose(f);
	if (!n || n == sizeof g_text || plan_read(&g_room, g_text, (u32)n) != 0) {
		fprintf(stderr, "plan_soft: %s\n", argc == 2 || argc == 3 ? "not a plan of this version" : "usage: plan_soft [--flows|--count|--show] PLAN.json < REQUESTS");
		return 2;
	}
	g_soft.p = &g_room.p;
	if (!strcmp(opt, "--count") || !strcmp(opt, "--show")) {
		count();
		if (opt[2] == 's')
			show();
		return 0;
	}
	for (u32 d = 0; d < 2 && flows; d++) {
		flows_fold(&g_flow[d], &g_room.p, d);
		flows_merge(&g_flow[d]);
	}
	while (fgets(line, sizeof line, stdin)) {
		char *verb = strtok(line, " \n"), *a = strtok(NULL, " \n"), *b = strtok(NULL, " \n");
		u8 eth[SOFT_FRAME];
		int len = b ? unhex(b, eth, sizeof eth) : -1;
		bool ok = false;
		int rc = 0;
		if (verb && b && len >= 0 && (!strcmp(verb, "up") || !strcmp(verb, "joinup"))) {
			for (u32 i = 0; i < g_room.p.nend && !ok; i++)
				if (plat_key_kind(g_room.p.end[i].key) == (!strcmp(a, "router") ? PLAT_K_ROUTER : PLAT_K_SELF))
					{
					ok = true;
					rc = go(flows, false, g_room.p.end[i].key, *verb == 'j', 0, eth, (u32)len);
				}
		} else if (verb && b && len >= 0 && !strcmp(verb, "down")) {
			plat_key in = PLAT_NO_KEY;
			for (u32 i = 0; i < g_room.p.ngem; i++)
				if (g_room.p.gem[i].id == strtoul(a, NULL, 0))
					in = g_room.p.gem[i].key;
			ok = true;
			rc = go(flows, true, in, false, (u16)strtoul(a, NULL, 0), eth, (u32)len);
		} else if (verb && a && !strcmp(verb, "group") && g_soft.ngroup < SOFT_GROUPS && unhex(a, g_soft.group[g_soft.ngroup], 6) == 6) {
			g_soft.ngroup++;
			ok = true;
		} else if (verb && !strcmp(verb, "forget")) {
			g_soft.nmac = g_soft.ngroup = 0;
			ok = true;
		} else if (verb && a && !strcmp(verb, "at")) {
			g_soft.now_s = (u32)strtoul(a, NULL, 10);
			ok = true;
		}
		puts(!ok ? "refused\n." : rc == -2 ? "unfolded\n." : ".");
	}
	return 0;
}
