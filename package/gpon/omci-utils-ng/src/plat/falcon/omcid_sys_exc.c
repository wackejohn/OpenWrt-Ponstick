/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_sys_exc.c — the frames the packet engine takes to the CPU: they come, and go on, by the network interface "exc", each behind a
 * header of the engine's (omcid_api_untag.c reads it) */
#include "falcon.h"
#include "io/io.h"
#include "slog/slog.h"
#include <syslog.h>
#include "mono/mono.h"
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/ioctl.h>

#if defined(NG_SYS)

#include <net/if.h>
#include <arpa/inet.h>            /* htons */
#include <net/ethernet.h>         /* ETH_P_ALL */
#include <netpacket/packet.h>     /* struct sockaddr_ll */

static int exc_send(struct plat *p, const u8 *frame, u32 len)
{
	return send(p->exc_fd, frame, len, 0) < 0 ? -errno : 0;
}

int falcon_exc_open(struct plat *p)
{
	struct ifreq ifr;
	struct sockaddr_ll sll;
	int fd, rc, ifindex;
	fd = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, htons(ETH_P_ALL));
	if (fd < 0)
		return -errno;
	memset(&ifr, 0, sizeof ifr);
	memcpy(ifr.ifr_name, "exc", 4);
	rc = ioctl(fd, SIOCGIFINDEX, &ifr);
	if (rc < 0) rc = -errno;
	if (rc < 0)
		goto fail;
	ifindex = ifr.ifr_ifindex;
	rc = ioctl(fd, SIOCGIFFLAGS, &ifr);
	if (rc < 0) rc = -errno;
	if (rc < 0)
		goto fail;
	ifr.ifr_flags = (short)(ifr.ifr_flags | IFF_UP);
	rc = ioctl(fd, SIOCSIFFLAGS, &ifr);
	if (rc < 0) rc = -errno;
	if (rc < 0)
		goto fail;
	for (int i = 0;; i++) {
		/* The link is up as soon as the interface is, but the kernel's link worker reports a first link (IFF_RUNNING) at most once
		 * a second for all interfaces together, so it could take that long to show here. Reading `carrier` makes the
		 * kernel do that worker's step for this interface at once. */
		char v[8];
		(void)io_read_file("/sys/class/net/exc/carrier", v, sizeof v);
		rc = ioctl(fd, SIOCGIFFLAGS, &ifr);
		if (rc < 0) rc = -errno;
		if (rc < 0)
			goto fail;
		if ((ifr.ifr_flags & (IFF_UP | IFF_RUNNING)) == (IFF_UP | IFF_RUNNING))
			break;
		if (i >= 50) {
			rc = -ETIMEDOUT;
			goto fail;
		}
		(void)mono_sleep_ms(100);
	}
	ifr.ifr_flags = (short)(ifr.ifr_flags | IFF_PROMISC);
	rc = ioctl(fd, SIOCSIFFLAGS, &ifr);
	if (rc < 0) rc = -errno;
	if (rc < 0)
		goto fail;
	memset(&sll, 0xff, sizeof sll);
	sll.sll_family = AF_PACKET;
	sll.sll_protocol = htons(ETH_P_ALL);
	sll.sll_ifindex = ifindex;
	sll.sll_hatype = 1;
	sll.sll_halen = 6;
	rc = bind(fd, (const struct sockaddr *)&sll, sizeof sll);   /* musl's bind (a raw o32 syscall until then) */
	if (rc < 0) {
		rc = -errno;
		goto fail;
	}
	p->exc_fd = fd;
	p->exc_send = exc_send;
	return 0;
fail:
	(void)close(fd);
	slog(LOG_DAEMON | LOG_ERR, "[omcid] the network interface exc does not come up (%d)", rc);
	return -1;
}

/* one frame a pass: the socket blocks when it is empty */
int falcon_exc_event(struct plat *p, struct plat_event *e)
{
	static u8 buf[FALCON_EXC_MAX];
	struct sockaddr_ll from;
	socklen_t fl = sizeof from;
	long n;
	if (p->exc_popped) {
		p->exc_popped = false;
		return 0;
	}
	memset(&from, 0, sizeof from);
	n = recvfrom(p->exc_fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
	if (n <= 0)
		return 0;
	p->exc_popped = true;
	falcon_frame(p, buf, (u32)n, &e->u.frame);
	if (from.sll_pkttype == PACKET_OUTGOING)   /* (zeroed above: an address the kernel did not fill reads PACKET_HOST) */
		e->u.frame.why = PLAT_FR_OWN;
	e->ev = PLAT_EV_FRAME;
	return 1;
}
#endif
