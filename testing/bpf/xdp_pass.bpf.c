// SPDX-License-Identifier: GPL-2.0
/* Pass-through program: attaching it moves the driver onto the XDP RX
 * path (page_pool + bpf_prog_run_xdp) without changing traffic flow, so
 * the normal stack (and frametest's AF_PACKET socket) still sees every
 * frame.  Used by the RX-integrity tests.
 */
#include <linux/bpf.h>
#include <bpf/bpf_helpers.h>

SEC("xdp")
int xdp_pass(struct xdp_md *ctx)
{
	return XDP_PASS;
}

char _license[] SEC("license") = "GPL";
