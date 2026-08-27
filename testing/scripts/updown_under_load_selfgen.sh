#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# T8 (self-redirect variant): interface down/up while ndo_xdp_xmit is
# exercised via redirect_self (a same-device DEVMAP redirect) -- for
# DUTs where xdp-trafficgen cannot load (see README, "T8").  Unlike
# xdp-trafficgen, redirect_self is a passive XDP attachment: it needs
# a peer flood to drive load, and stays attached across down/up on its
# own (attachment is independent of admin state), so there is no
# generator restart-loop here.
#
# Before running, start the flood on the PEER and leave it running for
# the whole test:
#   PEER# ./frametest tx -i $PEERIF -d $DUTMAC -s 34:1514 -p 50000
#
# usage: updown_under_load_selfgen.sh IFACE [CYCLES=20]
# WARNING: takes the link down repeatedly - do not run over that NIC's
# own ssh connection.
. "$(dirname "$0")/lib.sh"
need_root
IFACE=${1:?usage: $0 IFACE [cycles]}
CYCLES=${2:-20}

[ -x "$TESTDIR/redirect_self" ] || die "redirect_self missing (run 'make' in testing/)"

RUNDIR=$(mktemp -d /tmp/xdptest.updown.XXXXXX) || die "mktemp failed"
GEN_PID=""

cleanup() {
	if [ -n "$GEN_PID" ]; then
		kill "$GEN_PID" 2>/dev/null
		wait "$GEN_PID" 2>/dev/null
	fi
	rm -rf "$RUNDIR"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

dmesg_baseline

rx0=$(cat "/sys/class/net/$IFACE/statistics/rx_packets")
tx0=$(cat "/sys/class/net/$IFACE/statistics/tx_packets")

"$TESTDIR/redirect_self" -i "$IFACE" -o "$TESTDIR/bpf/xdp_redirect_self.bpf.o" &
GEN_PID=$!
sleep 1
kill -0 "$GEN_PID" 2>/dev/null || die "redirect_self failed to start (run it by hand to see why)"

# Pre-flight: both counters must be moving before we start flapping the
# link, otherwise the whole test would flap an idle link and "pass"
# vacuously -- this needs the peer flood already running (see usage
# above): rx_packets proves frames are arriving, tx_packets proves
# ndo_xdp_xmit is actually firing.
sleep 2
rx1=$(cat "/sys/class/net/$IFACE/statistics/rx_packets")
tx1=$(cat "/sys/class/net/$IFACE/statistics/tx_packets")
[ "$rx1" -gt "$rx0" ] ||
	die "no RX growth on $IFACE - is frametest tx running on the peer? (see usage)"
[ "$tx1" -gt "$tx0" ] ||
	die "RX is moving but TX is not - ndo_xdp_xmit redirect isn't firing"

for i in $(seq 1 "$CYCLES"); do
	sleep 1
	kill -0 "$GEN_PID" 2>/dev/null || die "redirect_self died unexpectedly"
	ip link set dev "$IFACE" down
	sleep 0.5
	ip link set dev "$IFACE" up
	printf '\rdown/up %d/%d' "$i" "$CYCLES"
done
echo
sleep 2

kill -0 "$GEN_PID" 2>/dev/null || die "redirect_self died unexpectedly"
[ "$(xdp_mode "$IFACE")" = driver ] ||
	die "XDP program no longer attached in driver mode after the final link-up"

# after the final link-up, load must resume: both counters must be
# moving again
rx2=$(cat "/sys/class/net/$IFACE/statistics/rx_packets")
tx2=$(cat "/sys/class/net/$IFACE/statistics/tx_packets")
sleep 2
rx3=$(cat "/sys/class/net/$IFACE/statistics/rx_packets")
tx3=$(cat "/sys/class/net/$IFACE/statistics/tx_packets")
[ "$rx3" -gt "$rx2" ] || die "no RX after the final link-up - load during the test is doubtful"
[ "$tx3" -gt "$tx2" ] || die "no TX after the final link-up - load during the test is doubtful"

dmesg_check || die "kernel complained during down/up under ndo_xdp_xmit load"
echo "PASS: $CYCLES down/up cycles under redirect load clean"
