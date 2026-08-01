// SPDX-License-Identifier: GPL-2.0
/* xsk_echo - AF_XDP copy-mode echo server.
 *
 * Replicates the EtherCAT master transport's kernel paths without
 * EtherCAT: a native XDP program redirects test frames (ethertype
 * 0x88B5) into an XSKMAP, the socket is bound in copy mode on queue 0,
 * and every received frame is MAC-swapped and transmitted back through
 * the XSK TX ring with a sendto() kick.  Run frametest in echo mode on
 * the peer to measure loss/corruption/RTT.
 *
 * Covered driver paths: native attach, XDP_REDIRECT to XSK (copy),
 * fill/completion ring churn, and TX through the regular xmit path via
 * xsk_generic_xmit — exactly what the EtherCAT master exercises.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <getopt.h>
#include <linux/if_ether.h>
#include <linux/if_link.h>
#include <linux/if_xdp.h>
#include <net/if.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include <xdp/xsk.h>

#define NUM_FRAMES	64
#define FRAME_SIZE	XSK_UMEM__DEFAULT_FRAME_SIZE
#define RING_SIZE	32
#define FQ_FILL		32
#define BATCH		16

static volatile sig_atomic_t stop;

static void on_sig(int sig)
{
	(void)sig;
	stop = 1;
}

struct ctx {
	struct xsk_ring_cons rx;
	struct xsk_ring_prod tx;
	struct xsk_ring_prod fq;
	struct xsk_ring_cons cq;
	struct xsk_umem *umem;
	struct xsk_socket *xsk;
	void *buf;
	uint64_t free_addr[NUM_FRAMES];
	unsigned int free_cnt;
	unsigned long long rx_frames, tx_frames, tx_fail;
};

static void die(const char *what, int err)
{
	fprintf(stderr, "%s: %s\n", what, strerror(err > 0 ? err : -err));
	exit(1);
}

/* Once the XDP program is attached, every exit path (including the
 * die()s during XSK setup) must detach it again - a leftover xdp_xsk
 * with an empty XSKMAP would silently pervert later baseline tests. */
static int detach_ifindex = -1;

static void detach_on_exit(void)
{
	if (detach_ifindex > 0)
		bpf_xdp_detach(detach_ifindex, XDP_FLAGS_DRV_MODE, NULL);
}

static void drain_cq(struct ctx *c)
{
	uint32_t idx = 0;
	unsigned int n, i;

	n = xsk_ring_cons__peek(&c->cq, BATCH, &idx);
	for (i = 0; i < n; i++)
		c->free_addr[c->free_cnt++] =
			*xsk_ring_cons__comp_addr(&c->cq, idx++);
	if (n)
		xsk_ring_cons__release(&c->cq, n);
}

static void refill_fq(struct ctx *c, uint64_t addr)
{
	uint32_t idx = 0;

	if (xsk_ring_prod__reserve(&c->fq, 1, &idx) == 1) {
		*xsk_ring_prod__fill_addr(&c->fq, idx) = addr;
		xsk_ring_prod__submit(&c->fq, 1);
	} else {
		c->free_addr[c->free_cnt++] = addr;
	}
}

int main(int argc, char **argv)
{
	struct xsk_umem_config ucfg = {
		.fill_size = FQ_FILL,
		.comp_size = RING_SIZE,
		.frame_size = FRAME_SIZE,
		.frame_headroom = XSK_UMEM__DEFAULT_FRAME_HEADROOM,
	};
	struct xsk_socket_config scfg = {
		.rx_size = RING_SIZE,
		.tx_size = RING_SIZE,
		.libxdp_flags = XSK_LIBXDP_FLAGS__INHIBIT_PROG_LOAD,
		.bind_flags = XDP_COPY | XDP_USE_NEED_WAKEUP,
	};
	const char *ifname = NULL, *obj_path = "bpf/xdp_xsk.bpf.o";
	struct bpf_object *obj;
	struct bpf_program *prog;
	struct ctx c = { 0 };
	int opt, ifindex, prog_fd, map_fd, err, queue = 0;
	unsigned long long last_rx = 0;
	uint32_t idx;
	unsigned int i;

	while ((opt = getopt(argc, argv, "i:o:q:h")) != -1) {
		switch (opt) {
		case 'i': ifname = optarg; break;
		case 'o': obj_path = optarg; break;
		case 'q': queue = atoi(optarg); break;
		default:
			fprintf(stderr,
				"usage: xsk_echo -i IFACE [-o xdp_xsk.bpf.o] [-q QUEUE]\n");
			return 2;
		}
	}
	if (!ifname) {
		fprintf(stderr, "xsk_echo: -i IFACE required\n");
		return 2;
	}
	ifindex = if_nametoindex(ifname);
	if (!ifindex)
		die("if_nametoindex", errno);

	signal(SIGINT, on_sig);
	signal(SIGTERM, on_sig);

	obj = bpf_object__open_file(obj_path, NULL);
	if (!obj)
		die("bpf_object__open_file", errno);
	err = bpf_object__load(obj);
	if (err)
		die("bpf_object__load", err);
	prog = bpf_object__find_program_by_name(obj, "xdp_xsk");
	if (!prog)
		die("find_program xdp_xsk", ENOENT);
	prog_fd = bpf_program__fd(prog);
	map_fd = bpf_object__find_map_fd_by_name(obj, "xsks_map");
	if (map_fd < 0)
		die("find xsks_map", ENOENT);

	/* Native (DRV) mode only: falling back to generic silently would
	 * invalidate the test. */
	if (atexit(detach_on_exit))
		die("atexit", ENOMEM);
	err = bpf_xdp_attach(ifindex, prog_fd, XDP_FLAGS_DRV_MODE, NULL);
	if (err)
		die("bpf_xdp_attach(DRV_MODE)", err);
	detach_ifindex = ifindex;

	if (posix_memalign(&c.buf, sysconf(_SC_PAGESIZE),
			   (size_t)NUM_FRAMES * FRAME_SIZE))
		die("posix_memalign", ENOMEM);
	err = xsk_umem__create(&c.umem, c.buf,
			       (size_t)NUM_FRAMES * FRAME_SIZE,
			       &c.fq, &c.cq, &ucfg);
	if (err)
		die("xsk_umem__create", err);
	err = xsk_socket__create(&c.xsk, ifname, queue, c.umem,
				 &c.rx, &c.tx, &scfg);
	if (err)
		die("xsk_socket__create (copy mode)", err);
	err = xsk_socket__update_xskmap(c.xsk, map_fd);
	if (err)
		die("xsk_socket__update_xskmap", err);

	/* Populate the fill queue with half the pool; the rest backs TX
	 * in flight. */
	err = xsk_ring_prod__reserve(&c.fq, FQ_FILL, &idx);
	if (err != FQ_FILL)
		die("initial fq reserve", EINVAL);
	for (i = 0; i < FQ_FILL; i++)
		*xsk_ring_prod__fill_addr(&c.fq, idx++) =
			(uint64_t)i * FRAME_SIZE;
	xsk_ring_prod__submit(&c.fq, FQ_FILL);
	for (i = FQ_FILL; i < NUM_FRAMES; i++)
		c.free_addr[c.free_cnt++] = (uint64_t)i * FRAME_SIZE;

	fprintf(stderr, "xsk_echo: %s queue %d, copy mode, native XDP\n",
		ifname, queue);

	while (!stop) {
		struct pollfd pfd = {
			.fd = xsk_socket__fd(c.xsk), .events = POLLIN,
		};
		uint32_t idx_rx = 0, idx_tx = 0;
		unsigned int rcvd, sent = 0;

		if (poll(&pfd, 1, 500) <= 0) {
			if (c.rx_frames != last_rx) {
				fprintf(stderr,
					"xsk_echo: rx=%llu tx=%llu tx_fail=%llu\n",
					c.rx_frames, c.tx_frames, c.tx_fail);
				last_rx = c.rx_frames;
			}
			continue;
		}

		drain_cq(&c);

		rcvd = xsk_ring_cons__peek(&c.rx, BATCH, &idx_rx);
		if (!rcvd)
			continue;
		for (i = 0; i < rcvd; i++) {
			uint64_t addr =
				xsk_ring_cons__rx_desc(&c.rx, idx_rx)->addr;
			uint32_t len =
				xsk_ring_cons__rx_desc(&c.rx, idx_rx)->len;
			uint8_t *pkt = xsk_umem__get_data(c.buf, addr);
			uint8_t tmp[ETH_ALEN];

			idx_rx++;
			c.rx_frames++;

			if (len >= ETH_HLEN) {
				memcpy(tmp, pkt, ETH_ALEN);
				memcpy(pkt, pkt + ETH_ALEN, ETH_ALEN);
				memcpy(pkt + ETH_ALEN, tmp, ETH_ALEN);
			}

			if (xsk_ring_prod__reserve(&c.tx, 1, &idx_tx) == 1) {
				xsk_ring_prod__tx_desc(&c.tx, idx_tx)->addr =
					addr;
				xsk_ring_prod__tx_desc(&c.tx, idx_tx)->len =
					len;
				xsk_ring_prod__submit(&c.tx, 1);
				sent++;
			} else {
				c.tx_fail++;
				refill_fq(&c, addr);
			}
		}
		xsk_ring_cons__release(&c.rx, rcvd);

		if (sent) {
			if (sendto(xsk_socket__fd(c.xsk), NULL, 0,
				   MSG_DONTWAIT, NULL, 0) < 0 &&
			    errno != EAGAIN && errno != ENOBUFS &&
			    errno != EBUSY)
				perror("sendto kick");
			c.tx_frames += sent;
		}

		/* Recycle completed TX frames into the fill queue. */
		drain_cq(&c);
		while (c.free_cnt) {
			uint32_t idx_fq = 0;

			if (xsk_ring_prod__reserve(&c.fq, 1, &idx_fq) != 1)
				break;
			*xsk_ring_prod__fill_addr(&c.fq, idx_fq) =
				c.free_addr[--c.free_cnt];
			xsk_ring_prod__submit(&c.fq, 1);
		}
		if (xsk_ring_prod__needs_wakeup(&c.fq))
			(void)recvfrom(xsk_socket__fd(c.xsk), NULL, 0,
				       MSG_DONTWAIT, NULL, NULL);
	}

	fprintf(stderr, "xsk_echo final: rx=%llu tx=%llu tx_fail=%llu\n",
		c.rx_frames, c.tx_frames, c.tx_fail);

	xsk_socket__delete(c.xsk);
	xsk_umem__delete(c.umem);
	bpf_xdp_detach(ifindex, XDP_FLAGS_DRV_MODE, NULL);
	detach_ifindex = -1;	/* already detached; disarm the atexit hook */
	bpf_object__close(obj);
	free(c.buf);
	return 0;
}
