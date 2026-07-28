// SPDX-License-Identifier: GPL-2.0
/* Drop frametest frames (ethertype 0x88B5) in the driver, pass all other
 * traffic so a management connection on the same NIC survives.  Used for
 * high-pps drop/page_pool-recycling stress.
 */
#include <linux/bpf.h>
#include <linux/if_ether.h>
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_endian.h>

#define FRAMETEST_ETHERTYPE 0x88B5

SEC("xdp")
int xdp_drop_test(struct xdp_md *ctx)
{
	void *data = (void *)(long)ctx->data;
	void *data_end = (void *)(long)ctx->data_end;
	struct ethhdr *eth = data;

	if ((void *)(eth + 1) > data_end)
		return XDP_PASS;

	if (eth->h_proto == bpf_htons(FRAMETEST_ETHERTYPE))
		return XDP_DROP;

	return XDP_PASS;
}

char _license[] SEC("license") = "GPL";
