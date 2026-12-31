# Peter-Pon's OMCI daemon on another chip

You have a GPON stick with a chip that is not Lantiq's FALC ON, a kernel driver or a vendor's
library for it, and you know C and Linux. This page takes you from an empty directory to a stick
that carries internet and TV with `omcid`, our OMCI daemon. You need not know OMCI, and nothing of
`omcid`'s own code.

What you get: a daemon that answers the operator's OLT like an ONT it knows, proven on another chip
on lines of several OLT makers, about 40 models of operators' ONTs, the owner's own VLAN choices,
and documents (JSON) for a web page of yours.

What you write: one directory, `plat/<your chip>/`. You edit no file that is there already.

## Words

| word | here it means |
|---|---|
| OLT | the operator's end of the fibre |
| OMCI | the messages in which the OLT sets your stick up, in a channel of their own on the fibre |
| PLOAM | the messages of the sign-in itself: serial number, password, time slots. Your chip or its driver does them |
| O1 to O7 | the states of the sign-in; in O5 the OLT has admitted the stick |
| GEM port, T-CONT | a numbered channel for frames on the fibre; a time slot group the OLT gives, with an Alloc-ID, in which GEM ports send |
| ME | one entity of OMCI: a class, a number, attributes. "263 0x8001" is number 0x8001 of class 263. The MIB is the list of all of them |
| ANI-G (class 263), UNI (class 11 and others) | the fibre's port; a port on the inside, here the router's |
| the router's port | the stick's host side, where the router it is plugged into sends and receives |
| persona | the model of an ONT that the stick shows the OLT |
| the plan | everything the forwarding has to do, as finished data. `omcid` makes it from the MIB and hands it to you |

## What omcid needs, and what it does not do

- **Linux.** Sockets, `/proc`, a monotonic clock. The time of day does not matter. Nothing of
  OpenWrt is needed.
- **32 or 64 bits, either byte order.** Numbers at the interface are always your CPU's own; only
  bytes on the wire are big-endian.
- **Memory:** about 5 MB on a PC. The program is one file: static and stripped 2.8 MB on a 64-bit
  PC, 1.8 MB for a 32-bit MIPS.
- **One process, one thread.** `omcid` alone opens the chip and makes all calls from one thread.
  Yours may have threads of its own; it tells `omcid` something only through a file descriptor that
  becomes readable.
- **Time.** Answer a call within 100 ms, `plat_plan_apply` within a second: an OLT that waits longer
  asks again, and gives up at some point. Only `plat_start` may wait for the laser.
- **Files:** settings in `/etc/config/gpon`, documents in `/var/run/omci-ng/`, what is kept over a
  restart in `/etc/omci-ng/`, the log to `/dev/log` (or the kernel's log). `/var/run`, `/var/lock`
  and `/tmp` have to be writable.
- **It does not:** bring up the chip, calibrate the laser, do the ranging and the PLOAM messages
  (your chip or its driver does), write a firmware, start the system, configure network interfaces,
  show web pages.
- **Licence:** `omcid` is GPL-2.0-only. A driver of your own beside it is yours. For a closed
  library that you link into it, that licence has terms; read them, we cannot advise you.

You need `gcc`, `make` and the C library for static linking (Fedora: `glibc-static`; Debian, Ubuntu,
Arch: there already).

## The files

| file | you |
|---|---|
| `src/omcid/omcid_plat.h` | **read and implement:** the OMCI channel, the sign-in, light, ports, counters |
| `plat/plan/plat_plan.h` | **read and implement:** the forwarding. Its first 100 lines are the exact rule for every frame |
| `plat/plan/plat_flow.h` | read it when your chip classifies a frame in ONE step (stage 4) |
| `plat/template/` | copy it |
| `plat/soft/` | the example: a platform without a chip, for the PC. `plat_soft.c` has every function (its OMCI channel is the kit's), `soft.c` is the forwarding in C |
| `plat/kit/` | the test kit. `line.txt` is the made-up line it plays |
| `plat/plan/*.c` | linked for you, never read |
| `plat/falcon/` | **no example:** the first chip is driven in an older way, entity by entity |

All commands below are run in the directory of this file (in the published tree:
`tree/package/gpon/omci-utils-ng/src`).

## The one rule: say "cannot", never "done"

Every function but `plat_open`, `plat_begin` and `plat_start` may answer `PLAT_CANNOT`, for a day or
for ever. What the OLT set is then kept and reads back, as on many real ONTs, and the line goes on.
What you must not do is answer 0 for something that did not happen: nobody will find it later. So
start with "cannot" everywhere and take the functions one by one. The other answers: `PLAT_OK` (0);
`PLAT_FULL`, no room now; `PLAT_FAILED`, the driver said no. There are no others: your driver's own
error numbers end in your directory. Put them into your log, they mean nothing to `omcid`, and a -1
of the driver's would read "cannot".

`omcid` is the same program for every chip, the first one included: nothing in it is compiled
differently for yours. Where the first chip's module has a way of its own that its OLTs know, it
says so in `struct plat_caps` (the last two fields); leave both false.

## Stage 0: it runs on your PC

```
make kit PLAT=soft
```

This builds `omcid` with the platform `soft` and the test kit, starts `omcid` in an empty directory
of its own, and plays a made-up line to it: the kit is the OLT. After the build it takes two seconds
and ends with

```
stage 1  omcid starts on the platform             yes  (1 of 1 as expected)
stage 2  OMCI in and out                          yes  (38 of 38 as expected)
stage 3  the line, the sign-in, the light         partly  (6 of 6 as expected)
         not there: voltage, bias, temperature
stage 4  the forwarding                           yes  (17 of 17 as expected)
         of the plan's objects the platform has 13 in force, 0 refused, 0 not known
stage 5  counters                                 yes  (3 of 3 as expected)
stage 6  TV                                       partly  (5 of 5 as expected)
```

"partly" is no fault: `soft` has no thermometer. Look into it while it runs: in one terminal
`make kit PLAT=soft STAY=1`, in another

```
build/plat/soft/kit --cli build/plat/soft/last mib_dump
build/plat/soft/kit --cli build/plat/soft/last 'managed_entity_get 262 0x8000'
```

The first lists the MIB, the second shows one entity, a T-CONT; `help` lists the commands. Enter in
the first terminal ends it. The files of the last run stay in `build/plat/soft/last/`: `log`,
`plan.json`, `var/run/omci-ng/service_map.json` (what the owner's page would say of each service).

*When it does not start:* "this system does not let you give a program a root of its own": some
distributions forbid that to ordinary users. Build as before, then run the kit itself with `sudo`:
`sudo build/plat/soft/kit --dir /tmp build/plat/soft/omcid_wire plat/kit/line.txt` (`--stay` behind
`kit` for STAY). Its files are root's then and stay in `/tmp/run.XXXXXX`, a new one each time;
`/tmp/last` leads to the last. So: `sudo build/plat/soft/kit --cli /tmp/last mib_dump`.

## Stage 1: an empty platform of your own starts

```
cp -r plat/template plat/mychip
mv plat/mychip/plat_template.c plat/mychip/plat_mychip.c
make kit PLAT=mychip
```

Every `.c` file in `plat/mychip/` is compiled; that is all the build has to know. (Files that end in
`_main.c` or `_test.c` are left out.) The kit now says "yes" for the stages 1 and 2 and "not yet"
for most of the rest, and names what is missing. This table is your list of work from here on.

Now put your chip's numbers into `g_caps`: how many T-CONTs (1 to 64), queues, GEM ports; the
router's ports stay 1 on a stick (4 at the most). **The OLT is shown
these numbers, so fewer is right and more is not.** An OLT that sees 8 T-CONTs may use all 8. It is
a word to the OLT, no lock: when it makes more GEM ports than you said, it is told "done" all the
same, up to 128, and the refusal is yours, in the plan (stage 4).

For your module, name its compiler, and what your driver's library needs in `plat/mychip/plat.mk`
(`PLAT_FL`, `PLAT_LIBS`; the head of `plat/plat.mk` lists them):

```
make omcid kit-build PLAT=mychip PLAT_CC=mips-linux-gnu-gcc
```

(Another compiler than the last time builds everything anew, half a minute.)

Copy `omcid_wire` and `kit` from `build/plat/mychip/` and `line.txt` and `plan.json` from
`plat/kit/` to one directory of the module. **Take the fibre out first**, then, with no other
`omcid` running:

```
./omcid_wire &
./kit --here line.txt
```

You get the same table, this time from your CPU and your chip. `omcid_wire` is `omcid` with one
difference: the messages come from the kit, not from your OMCI channel. `omcid`, beside it, is the
program for the line.

- *The usual mistake:* a big number in `g_caps`, "to be safe".

## Stage 2: OMCI in and out

The kit has shown that the operator's side answers on your platform: some 230 messages, from the MIB
reset to a TV service, three requests among them that have to be refused. You did nothing for it,
and nothing of yours was tried: the kit's messages do not go through your platform. What is yours is
the channel to the real OLT: `plat_open`, `plat_begin` where the driver has to be told to begin, and
`plat_fds` (the descriptors to wait on, the one with the OMCI messages first), `plat_event` (the
next event of one of them, without waiting), `plat_omci_send`.

Most drivers hand OMCI messages out through a network interface, a netlink socket or a character
device. With one descriptor it looks like this:

```c
#include "kit/wire.h"
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

struct plat {
	int fd;                                 /* the OMCI messages */
	u8 msg[2048];
	int state_fd;                           /* these two are for stage 3 */
	struct plat_signin signin;
};

int plat_open(struct plat **p, struct omci_ctx *ctx)
{
	(void)ctx;
	*p = &g_plat;
	g_plat.fd = open("/dev/mychip_omci", O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (g_plat.fd < 0)
		g_plat.fd = kit_fibre();        /* on the PC, below */
	return g_plat.fd < 0 ? PLAT_FAILED : PLAT_OK;
}

u32 plat_fds(const struct plat *p, int fds[PLAT_FDS_MAX]) { fds[0] = p->fd; return 1; }

int plat_event(struct plat *p, int fd, struct plat_event *e)
{
	ssize_t n;
	e->ev = PLAT_EV_NONE;
	if (fd < 0 || fd != p->fd)
		return 0;                       /* plat_tick asks with -1 */
	n = read(p->fd, p->msg, sizeof p->msg);
	if (n <= 0)
		return n == 0 || errno == EAGAIN || errno == EINTR ? 0 : PLAT_FAILED;
	e->ev = PLAT_EV_OMCI;
	e->u.omci.msg = p->msg;                 /* no header of the driver's in front */
	e->u.omci.len = (u32)n;
	return 1;                               /* omcid asks again until you answer 0 */
}

int plat_omci_send(struct plat *p, const u8 *msg, u32 len)
{
	return write(p->fd, msg, len) == (ssize_t)len ? PLAT_OK : PLAT_FAILED;
}
```

`kit_fibre()` is the kit in the place of the driver. It answers -1 where no kit started `omcid`, so
on the module a driver that does not open ends `omcid`, as it should.

A message comes with its check value (the last 4 bytes) or without. It leaves without: 44 bytes for
a plain one. If your driver does not add the check value, you do: `crc32_aal5` in
`lib/crc32/crc32.h`, over the 44 bytes, high byte first.

- *See that it works:* `make kit PLAT=mychip OWN=1`. Now the same messages go through YOUR
  `plat_event` and `plat_omci_send`; without `OWN=1` nothing comes from there. The table ends with
  "OMCI through the platform's own channel".
- *The usual mistakes:* a `read` that blocks, or an answer 1 for ever (`omcid` has one thread, so
  everything stops, and the kit says that nobody answers); the driver's own header left in front of
  the message; the vendor's own OMCI daemon still running on the module (the table at the end says
  how to find it).

## Stage 3: the line, the sign-in, the light

| function | what it does |
|---|---|
| `plat_id_set`, `plat_id_get` | serial number and password. `omcid` hands over what `/etc/config/gpon` says before it builds the MIB. Never log them |
| `plat_start` | wait until the transmitter is ready, then switch the line on |
| `plat_line_set`, `plat_line_get`, `plat_line_cycle` | the line off and on: a new sign-in |
| `plat_signin_get`, and `PLAT_EV_SIGNIN` from `plat_event` | the state, O1 to O7, and each change of it |
| `plat_light_get`, `plat_light_words`, `plat_ranging_get` | readings, in the units the header names |

The settings are a small text file; this is enough for the beginning:

```
config gpon 'onu'
	option nSerial 'GPON24882488'
	option ploam_password '0123456789'
```

The state needs a second descriptor. In `plat_fds`: `fds[1] = p->state_fd; return 2;`, and at the
top of `plat_event`:

```c
	if (fd >= 0 && fd == p->state_fd) {
		const u32 now = my_state(p);    /* read the change: the fd is quiet again */
		if (now == p->signin.state)
			return 0;
		p->signin = (struct plat_signin){ .state = now, .before = p->signin.state };
		e->ev = PLAT_EV_SIGNIN;
		e->u.signin = p->signin;
		return 1;
	}
```

**`plat_line_cycle`** is called once, BEFORE `plat_open`, when `omcid` was started again and the
stick was not: the OLT has to set it up anew. Nothing of yours is open yet, so open the driver for
this one call, or answer `PLAT_CYCLE_NO_CHIP`; then the OLT may go on as if nothing had happened,
and `omcid` knows no service.

**Light** is counted in steps of 0.002 dB: -20 dBm is -10000, `*v = (u16)-10000`, 0xD8F0.
`PLAT_L_RX_UW` and `PLAT_L_TX_UW` are readings of their own, the same light over 1 microwatt instead
of 1 milliwatt, 30 dB more: +5000 for -20 dBm. `omcid` does not make one from the other.

- *An honest "cannot":* a sensor the chip has not. The OLT is told that this one attribute cannot be
  read, all others are answered. Never answer 0: 0 is a reading.
- *What is seen:* the OLT admits the stick and starts to set it up; that is a few hundred messages
  in some seconds.
- *See that it works:* the kit's list "what the platform answers when it is asked" has every
  reading. On the module `./kit --cli 'managed_entity_get 263 0x8001'` shows the light as the OLT
  reads it (0 there also stands for a reading that is missing). Then the fibre, and `omcid` instead
  of `omcid_wire`: `/var/run/omci-ng/omcid.json` says `"ploam_state":5`, `omci_stats.json` beside it
  counts the messages, and `./kit --cli mib_dump` has entities of the classes 45, 47 and 268 which
  the OLT made.
- *The usual mistake:* the line goes on in `plat_open`. Then the OLT speaks before there is a MIB to
  answer from.

## Stage 4: one service, internet

`plat_plan_apply` gets the whole forwarding as one plan, whenever something of it changed. Make your
hardware equal to it and say for each object what became of it. It is worth an hour to read the
stages at the head of `plat/plan/plat_plan.h`. The plan of the kit's line is `plat/kit/plan.json`;
in words:

- a T-CONT with the Alloc-ID 1024, a queue in it, a GEM port 1000 that uses the queue, at most
  12,500,000 bytes per second each way;
- the router's port. Rules towards the OLT: an untagged frame gets VLAN 100, a tagged one is thrown
  away. From the OLT: VLAN 100 is taken off;
- a service: GEM port 1000, which only VLAN 100 may pass. It and the router's port are on one
  bridge;
- a second service on the same bridge, for TV: GEM port 4001, VLAN 200.

Begin with exactly this: T-CONT, queue, GEM port, the rules, the filter. This stage is the real work
of a port; the bookkeeping around it is done for you. `plan_walk` compares the plan with what is in
force, calls you for one object at a time, the T-CONT before the queue and the queue before the GEM
port that uses it, and writes the outcomes. You write what it calls:

```c
static int my_clear(void *hw)                   /* nobody knows what the chip has: all of it goes */
{
	return my_tables_empty(hw);
}

static int my_add(void *hw, plat_key key, const void *obj, struct plat_outcome *x)
{
	struct plat *p = hw;
	(void)x;                                /* x->text: what is not as asked, in words */
	switch (plat_key_kind(key)) {
	case PLAT_K_TCONT: return my_tcont(p, key, obj);        /* 0, PLAT_FULL, PLAT_FAILED */
	default:           return PLAT_CANNOT;                  /* not yet */
	}
}

static int my_remove(void *hw, plat_key key, const void *was)
{
	(void)was;
	return my_row_free(hw, key);            /* 0: nothing of it is left */
}

static const struct plan_ops ops = { my_clear, my_add, NULL, my_remove };
```

and the body of `plat_plan_apply` is `return plan_walk(&ops, p, now, was, unsure, nunsure, o, n);`.

What `obj` points to goes by the kind of the key:

| kind | `obj` is a | with a list of its own |
|---|---|---|
| `PLAT_K_TCONT`, `PLAT_K_QUEUE`, `PLAT_K_GEM` | `struct plat_tcont`, `plat_queue`, `plat_gem` | |
| `PLAT_K_VUP`, `PLAT_K_VDOWN` | `struct plat_vset`, rules | `r` |
| `PLAT_K_BRIDGE` | `struct plat_bridge` | `own` |
| `PLAT_K_SERVICE` | `struct plat_service` | `gem_down`, `mac` |
| `PLAT_K_ROUTER`, `PLAT_K_SELF`, `PLAT_K_MANAGEMENT` | `struct plat_end` | `mac` |

**The object and its list are `omcid`'s, and good until the call returns.** Copy the list as well
when you keep the object: a copy of the struct alone still points into memory that the next plan
overwrites.

Keep a table of your own from key to row: a key stays the same as long as the thing does. Without a
`change` function (the NULL) an object that changed is taken away and added anew, and its frames
stop for a moment; write one when that hurts. What an object needs and did not get, `plan_walk`
refuses in your name. Two objects do without a part: a service without one of its GEM ports, and the
router's port without its rules for joins and for TV (`vup_join`, `vdown_tv`). So a chip that cannot
do TV still carries the internet. They come to you all the same, with the key of what you refused:
look every key up in your table, and take one that is not there for "none".

**A chip that classifies a frame in one step** (match, change, GEM port) does not have to follow the
stages. Call `flows_fold` and `flows_merge` (`plat/plan/plat_flow.h`) on `now`, once for each
direction: you get one ordered list, the first match decides. They are linked already. For the kit's
line:

```
make build/host/plan_soft
build/host/plan_soft --show plat/kit/plan.json
```

prints two flows towards the OLT and three from it, for example
`down   1 gem/0x0101 tags{1} [100] -> router/0x0001 pop1 learn`: a frame with one tag, VLAN 100,
from that GEM port goes to the router without the tag. The groups of TV and the address table stay
outside the flows; the header says how.

**The router's port** belongs here too: `plat_port_set`, `plat_port_on`, `plat_port_pass`,
`plat_port_works`, `plat_port_type`, and `PLAT_EV_LINK`.

- *An honest "cannot":* `PLAT_REFUSED` with a few words in `text`. The OLT was told "done" long
  before, there is no way back for that; the owner reads that the service is not delivered, and your
  words.
- *See that it works:* `make kit PLAT=mychip` (or `--here` on the module) says how many objects are
  in force and lists the others. If your platform can say what it does with a frame (a simulator, a
  trace of the chip), write `plat_kit_line` (`plat/kit/wire.h`), and the kit compares frames as
  well. On the line, the router gets an address.
- *The usual mistakes:* one table of learned addresses for all VLANs, though the plan names VLANs
  with a table of their own (`own`): two services behind one gateway address then steal each other's
  frames. Addresses kept when their bridge goes, or their port moves to another one: frames are then
  sent to where nobody is. An untagged frame treated like one with VLAN 0.

**A line of your own.** Copy `plat/kit/line.txt` to a directory of yours, say `mine/`, and change
it; the head of `plat/kit/kit.c` has its words. Then `make kit PLAT=mychip LINE=mine/line.txt`. The
first time the kit says that there is no plan to compare with: look at the one `omcid` made, and
when it is what you meant, `cp build/plat/mychip/last/plan.json mine/` and run it again. Keep the
`plan` line in front of the first `frame`: it waits until the plan is made.

## Stage 5: the rest of the plan, and counters

- Queues: `prio`, `weight`, early drop (`green`, `yellow`), which is a wish: do what the chip can
  and say in `text` what differs.
- Limits: `lup` and `ldown` of a GEM port, in bytes per second. The unit the OLT meant is settled
  already.
- What may leave a port: `mac`, `drop`, `mac_limit`, the priority from the DSCP.
- `plat_light_limits_set`, and `PLAT_EV_ALARM` when a limit is passed: the OLT gets an alarm.
- `plat_count_get`: totals since the start, for the router's port and for each GEM port by its
  number. When the chip keeps no quarter hours, fail `PLAT_SPAN_NOW` and `PLAT_SPAN_LAST`. **`omcid`
  does not make them from the totals yet:** the operator's 15-minute statistics then stay without
  values.

- *See that it works:* the stages 4 and 5 of the kit, and a speed test on the line: the limit you
  measure is the one in `last/plan.json`.
- *The usual mistake:* bits for bytes.

## Stage 6: TV, watching the router, time, sleep, images

- **TV.** `plat_frame_want` with `1 << PLAT_FR_JOIN`: from now on the chip gives IGMP and MLD frames
  to the CPU and forwards none of them itself. Hand each to `omcid` as `PLAT_EV_FRAME`;
  `plat_frame_pass` sends the last one on, unchanged. `plat_group_set` says which channel the router
  watches: only then do frames of a `multicast` GEM port reach it. The kit plays a join and looks
  for both. *Cannot:* then no channel reaches the router, and `tv.json` shows none as watched.
- **Watching the router.** `1 << PLAT_FR_DHCP`, `1 << PLAT_FR_PPPOE`: copies, for minutes at a time.
  The owner's page then says whether the router asks for an address and gets one. A comfort:
  "cannot" costs nothing.
- **Time and sleep.** `plat_tod_set` (the OLT's time of day), `plat_sleep_set` (power saving),
  `plat_quarter_restart`.
- **Images.** `plat_images`: which of the module's two firmware images runs. An OLT asks, and may
  offer a new one; `omcid` never writes one.

- *See that it works:* stage 6 of the kit says "yes"; on the line a TV receiver keeps its picture
  for more than five minutes (an OLT asks again who watches; a stick that loses that question loses
  the picture).

## More: the models, the settings, the documents

- To some OLTs a stick has to look like the operator's own ONT. `make build/personas.json` (Python
  3) compiles our models; copy `build/personas.json`, `build/oem_tables/` and `build/mib_rows/` to
  `/usr/share/omci-ng/` on the module. `./omcid --library-names` lists them (nothing, without those
  files), `option persona '<name>'` chooses one. There are 121 names: about 40 are described whole,
  the others by their identity alone (maker, type, versions). The build names these: "81 device(s)
  without an entry" is no error.
- After a change of `/etc/config/gpon` send `omcid` a SIGHUP: it reads the file and signs in anew
  only when it has to. (A new serial number or password: start `omcid` again.)
- `/var/run/omci-ng/`: `omcid.json` (the state), `service_map.json` (each service, and why it is not
  delivered), `tv.json`.

## Still the first chip's

Two things in `src/omcid/` belong to the FALC ON and not to `omcid`. They do nothing on your module,
and the next release moves them to `plat/falcon/`:

- `omcid_soe.c`, which learns the upstream timing: it reads `/proc/driver/onu/gtc_alarm`, a file of
  our own driver. Without that file it learns nothing and writes nothing.
- `olt_type` (`omcid_me_equip.c`): a start value for the FALC ON's packet engine, chosen by the
  OLT's maker and written to `/etc/omci-ng/`. Nothing of yours reads it.

## When something is not as expected

| you see | look at |
|---|---|
| the kit: `DIFFERS` in stage 2 | `omcid`, not you. If you changed nothing in `src/` or `plat/plan/`, tell us |
| `DIFFERS` for a frame | your forwarding: `plat_plan.h` says stage by stage what has to happen to it |
| "omcid ended before it was ready" | `last/log`: any answer but `PLAT_OK` from `plat_open`, `plat_begin` or `plat_start` ends it |
| the log says "the chip cannot do", "has no room for", "failed at" | your own outcomes, one line for each object that is not in force |
| the log says "no MIB can be made of the platform's numbers" | `g_caps`: the line names what `omcid` takes |
| the log says "this line is larger than a plan can be" | `omcid`, not you: the OLT set up more than `PLAN_...` in `plat_plan.h` holds. Nothing is cut to size; what was in force stays. Tell us |
| messages are missing, or every second one | another program reads the channel, mostly the vendor's own OMCI daemon. Stop it, and whatever starts it again, before `omcid`. Who it is: `ls -l /proc/[0-9]*/fd` shows which process has `mychip_omci` open; for netlink the column Pid of `/proc/net/netlink`; for a network interface the inode in `/proc/net/packet`, looked for as `socket:[inode]` in the same `ls` |
| O5, and the OLT sets nothing up | the serial number, or the model the OLT expects; `omci_stats.json` shows whether messages arrive |

`make kit PLAT=mychip V=1` shows the commands of the build.
