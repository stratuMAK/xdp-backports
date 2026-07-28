#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# T8: interface down/up while XDP TX traffic is injected via
# xdp-trafficgen (ndo_xdp_xmit) -- exercises the ENETDOWN guards and
# ring-teardown quiescing.  Expect trafficgen errors while down (fine);
# fail on any kernel splat.
# usage: updown_under_load.sh IFACE DSTMAC [CYCLES=20]
# WARNING: takes the link down repeatedly - do not run over that NIC's
# own ssh connection.
. "$(dirname "$0")/lib.sh"
need_root
IFACE=${1:?usage: $0 IFACE DSTMAC [cycles]}
DSTMAC=${2:?usage: $0 IFACE DSTMAC [cycles]}
CYCLES=${3:-20}

command -v xdp-trafficgen >/dev/null || die "xdp-trafficgen missing (apt install xdp-tools)"

dmesg_baseline
(
	# restart trafficgen whenever it exits (it will, when the link drops)
	while [ ! -e /tmp/xdptest.updown.stop ]; do
		xdp-trafficgen udp "$IFACE" --dst-mac "$DSTMAC" \
			--dst-addr fe80::2 --pps 50000 >/dev/null 2>&1
		sleep 0.2
	done
) &
GEN_PID=$!
trap 'touch /tmp/xdptest.updown.stop; kill $GEN_PID 2>/dev/null; wait 2>/dev/null; rm -f /tmp/xdptest.updown.stop' EXIT

for i in $(seq 1 "$CYCLES"); do
	sleep 1
	ip link set dev "$IFACE" down
	sleep 0.5
	ip link set dev "$IFACE" up
	printf '\rdown/up %d/%d' "$i" "$CYCLES"
done
echo
sleep 2

dmesg_check || die "kernel complained during down/up under ndo_xdp_xmit load"
echo "PASS: $CYCLES down/up cycles under redirect load clean"
