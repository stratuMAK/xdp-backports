#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# T7: attach/detach churn under background traffic.
# usage: attach_detach_loop.sh IFACE [ITERATIONS=50] [PING_TARGET]
# Cycles native attach/detach of the pass program (and a program swap
# pass->echo->pass) while an optional ping floods in the background.
. "$(dirname "$0")/lib.sh"
need_root
IFACE=${1:?usage: $0 IFACE [iterations] [ping-target]}
ITER=${2:-50}
TARGET=${3:-}

dmesg_baseline
if [ -n "$TARGET" ]; then
	ping -q -f -i 0.01 "$TARGET" >/dev/null 2>&1 &
	PING_PID=$!
	trap '[ -n "${PING_PID:-}" ] && kill $PING_PID 2>/dev/null' EXIT
fi

for i in $(seq 1 "$ITER"); do
	xdp_attach "$IFACE" xdp_pass.bpf.o
	[ "$(xdp_mode "$IFACE")" = driver ] || die "iteration $i: not in driver mode"
	xdp_replace "$IFACE" xdp_echo.bpf.o  # swap program, no detach
	[ "$(xdp_mode "$IFACE")" = driver ] ||
		die "iteration $i: not in driver mode after swap"
	xdp_detach "$IFACE"
	printf '\rattach/detach %d/%d' "$i" "$ITER"
done
echo

dmesg_check || die "kernel complained during attach/detach churn"
echo "PASS: $ITER attach/swap/detach cycles clean"
