#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# T9: module reload churn -- open/close/teardown paths and page_pool
# leak detection (the kernel warns at pool destroy if pages leaked;
# XDP-path leaks would surface here).
# usage: module_reload_loop.sh IFACE MODULE [CYCLES=10]
#   MODULE: genet_xdp | macb_xdp | e1000e_xdp | r8169_xdp
# WARNING: kills connectivity on IFACE while cycling; run from console.
. "$(dirname "$0")/lib.sh"
need_root
IFACE=${1:?usage: $0 IFACE MODULE [cycles]}
MODULE=${2:?usage: $0 IFACE MODULE [cycles]}
CYCLES=${3:-10}

dmesg_baseline
for i in $(seq 1 "$CYCLES"); do
	xdp_attach "$IFACE" xdp_pass.bpf.o
	ip link set dev "$IFACE" up
	sleep 1
	ip link set dev "$IFACE" down
	rmmod "$MODULE" || die "iteration $i: rmmod failed"
	sleep 0.5
	modprobe "$MODULE" || die "iteration $i: modprobe failed"
	# iface name can take a moment to reappear
	for _ in $(seq 1 20); do
		ip link show dev "$IFACE" >/dev/null 2>&1 && break
		sleep 0.5
	done
	ip link show dev "$IFACE" >/dev/null 2>&1 || die "iteration $i: $IFACE gone"
	printf '\rreload %d/%d' "$i" "$CYCLES"
done
ip link set dev "$IFACE" up
echo

dmesg_check || die "kernel complained during module reload churn (page_pool leak?)"
echo "PASS: $CYCLES module reload cycles clean"
