// SPDX-License-Identifier: GPL-2.0
/* XDP_TX echo: swap src/dst MAC of frametest frames (ethertype 0x88B5)
 * and bounce them back out the same port; pass all other traffic.
 * Exercises the driver's XDP_TX path (TSB/padding/FCS handling, TX ring
 * locking, page_pool TX completion) against a frametest echo-client on
 * the peer.
 */
#include <linux/bpf.h>
#include <linux/if_ether.h>
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_endian.h>

#define FRAMETEST_ETHERTYPE 0x88B5

SEC("xdp")
int xdp_echo(struct xdp_md *ctx)
{
	void *data = (void *)(long)ctx->data;
	void *data_end = (void *)(long)ctx->data_end;
	struct ethhdr *eth = data;
	unsigned char tmp[ETH_ALEN];
	int i;

	if ((void *)(eth + 1) > data_end)
		return XDP_PASS;

	if (eth->h_proto != bpf_htons(FRAMETEST_ETHERTYPE))
		return XDP_PASS;

	for (i = 0; i < ETH_ALEN; i++)
		tmp[i] = eth->h_source[i];
	for (i = 0; i < ETH_ALEN; i++)
		eth->h_source[i] = eth->h_dest[i];
	for (i = 0; i < ETH_ALEN; i++)
		eth->h_dest[i] = tmp[i];

	return XDP_TX;
}

char _license[] SEC("license") = "GPL";
