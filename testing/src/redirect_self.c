// SPDX-License-Identifier: GPL-2.0
/* redirect_self - native-XDP ndo_xdp_xmit load generator.
 *
 * Attaches xdp_redirect_self.bpf.o (native/DRV mode) and points its
 * one-entry DEVMAP at the DUT's own ifindex, so every incoming
 * frametest frame (ethertype 0x88B5) is redirected straight back out
 * through ndo_xdp_xmit.  Stays attached until signalled; drive load by
 * running frametest tx on the PEER against this interface.
 *
 * Stand-in for xdp-trafficgen on kernels where it fails to load (the
 * bundled xdp_sample skeleton references the xdp_redirect_map_err
 * tracepoint, which upstream removed from the kernel in 2025 -- see
 * testing/README.md, "T8").  Unlike xdp-trafficgen this does not need
 * to be restarted across a link down/up: the XDP attachment itself is
 * independent of admin state, so it just sits idle while the link is
 * down and resumes redirecting the moment frames arrive again.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <getopt.h>
#include <linux/if_link.h>
#include <net/if.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <bpf/bpf.h>
#include <bpf/libbpf.h>

static volatile sig_atomic_t stop;

static void on_sig(int sig)
{
	(void)sig;
	stop = 1;
}

static void die(const char *what, int err)
{
	fprintf(stderr, "%s: %s\n", what, strerror(err > 0 ? err : -err));
	exit(1);
}

/* Every exit path (including the die()s below) must detach again - a
 * leftover xdp_redirect_self would silently pervert later tests. */
static int detach_ifindex = -1;

static void detach_on_exit(void)
{
	if (detach_ifindex > 0)
		bpf_xdp_detach(detach_ifindex, XDP_FLAGS_DRV_MODE, NULL);
}

int main(int argc, char **argv)
{
	const char *ifname = NULL, *obj_path = "bpf/xdp_redirect_self.bpf.o";
	struct bpf_object *obj;
	struct bpf_program *prog;
	int opt, ifindex, prog_fd, map_fd, err;
	__u32 key = 0, val;

	while ((opt = getopt(argc, argv, "i:o:h")) != -1) {
		switch (opt) {
		case 'i': ifname = optarg; break;
		case 'o': obj_path = optarg; break;
		default:
			fprintf(stderr, "usage: redirect_self -i IFACE [-o xdp_redirect_self.bpf.o]\n");
			return 2;
		}
	}
	if (!ifname) {
		fprintf(stderr, "redirect_self: -i IFACE required\n");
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
	prog = bpf_object__find_program_by_name(obj, "xdp_redirect_self");
	if (!prog)
		die("find_program xdp_redirect_self", ENOENT);
	prog_fd = bpf_program__fd(prog);
	map_fd = bpf_object__find_map_fd_by_name(obj, "tx_devmap");
	if (map_fd < 0)
		die("find tx_devmap", ENOENT);

	/* Native (DRV) mode only: a silent generic fallback would
	 * invalidate the test. */
	if (atexit(detach_on_exit))
		die("atexit", ENOMEM);
	err = bpf_xdp_attach(ifindex, prog_fd, XDP_FLAGS_DRV_MODE, NULL);
	if (err)
		die("bpf_xdp_attach(DRV_MODE)", err);
	detach_ifindex = ifindex;

	val = (__u32)ifindex;
	err = bpf_map_update_elem(map_fd, &key, &val, BPF_ANY);
	if (err)
		die("bpf_map_update_elem(tx_devmap)", err);

	fprintf(stderr,
		"redirect_self: %s attached (native XDP), redirecting to self via devmap\n",
		ifname);

	while (!stop)
		pause();

	bpf_xdp_detach(ifindex, XDP_FLAGS_DRV_MODE, NULL);
	detach_ifindex = -1;	/* already detached; disarm the atexit hook */
	bpf_object__close(obj);
	return 0;
}
