// SPDX-License-Identifier: GPL-2.0
/* Redirect frametest frames (ethertype 0x88B5) to an AF_XDP socket,
 * pass everything else (management traffic survives).  Loaded by
 * xsk_echo, which registers its socket in xsks_map.  This mirrors the
 * EtherCAT master's transport: XDP_REDIRECT into an XSKMAP with the
 * socket bound in copy mode.
 */
#include <linux/bpf.h>
#include <linux/if_ether.h>
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_endian.h>

#define FRAMETEST_ETHERTYPE 0x88B5

struct {
	__uint(type, BPF_MAP_TYPE_XSKMAP);
	__uint(max_entries, 64);
	__uint(key_size, sizeof(__u32));
	__uint(value_size, sizeof(__u32));
} xsks_map SEC(".maps");

SEC("xdp")
int xdp_xsk(struct xdp_md *ctx)
{
	void *data = (void *)(long)ctx->data;
	void *data_end = (void *)(long)ctx->data_end;
	struct ethhdr *eth = data;

	if ((void *)(eth + 1) > data_end)
		return XDP_PASS;

	if (eth->h_proto != bpf_htons(FRAMETEST_ETHERTYPE))
		return XDP_PASS;

	return bpf_redirect_map(&xsks_map, ctx->rx_queue_index, XDP_PASS);
}

char _license[] SEC("license") = "GPL";
