// SPDX-License-Identifier: GPL-2.0
/* Redirect frametest frames (ethertype 0x88B5) back out the same
 * interface through a one-entry DEVMAP pointing at the DUT itself.
 * Unlike xdp_echo's XDP_TX, a DEVMAP redirect goes through
 * dev_map_enqueue()/bq_xmit_all() -> ndo_xdp_xmit() -- the same
 * driver entry point xdp-trafficgen exercises.  Used as a drop-in
 * ndo_xdp_xmit load generator for T8 on kernels where xdp-trafficgen
 * cannot load (see README, "T8").
 */
#include <linux/bpf.h>
#include <linux/if_ether.h>
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_endian.h>

#define FRAMETEST_ETHERTYPE 0x88B5

struct {
	__uint(type, BPF_MAP_TYPE_DEVMAP);
	__uint(max_entries, 1);
	__uint(key_size, sizeof(__u32));
	__uint(value_size, sizeof(__u32));
} tx_devmap SEC(".maps");

SEC("xdp")
int xdp_redirect_self(struct xdp_md *ctx)
{
	void *data = (void *)(long)ctx->data;
	void *data_end = (void *)(long)ctx->data_end;
	struct ethhdr *eth = data;

	if ((void *)(eth + 1) > data_end)
		return XDP_PASS;

	if (eth->h_proto != bpf_htons(FRAMETEST_ETHERTYPE))
		return XDP_PASS;

	return bpf_redirect_map(&tx_devmap, 0, XDP_PASS);
}

char _license[] SEC("license") = "GPL";
