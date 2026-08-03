# SPDX-License-Identifier: GPL-2.0
# Shared helpers for the local DUT stress scripts.  Source, don't run.

set -u

TESTDIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

die() { echo "FAIL: $*" >&2; exit 1; }

need_root() { [ "$(id -u)" = 0 ] || die "run as root"; }

# Record a dmesg baseline; dmesg_check later fails on new WARN/BUG/oops
# or page_pool leak complaints.
dmesg_baseline() { dmesg | wc -l > /tmp/xdptest.dmesg.base; }

dmesg_check() {
	local base bad
	base=$(cat /tmp/xdptest.dmesg.base 2>/dev/null || echo 0)
	bad=$(dmesg | tail -n "+$((base + 1))" | grep -iE \
		"WARNING|BUG:|Oops|Call Trace|page_pool.*leak|watchdog|deadlock|scheduling while atomic" \
		|| true)
	if [ -n "$bad" ]; then
		echo "---- suspicious kernel messages ----" >&2
		echo "$bad" >&2
		return 1
	fi
	return 0
}

xdp_attach() { # iface obj
	ip link set dev "$1" xdp obj "$TESTDIR/bpf/$2" sec xdp ||
		die "native XDP attach of $2 on $1"
}

xdp_detach() { ip link set dev "$1" xdp off 2>/dev/null || true; }

xdp_mode() { # iface -> prints driver|generic|none
	ip -d link show dev "$1" | grep -q " xdpgeneric " && { echo generic; return; }
	ip -d link show dev "$1" | grep -q " xdp " && { echo driver; return; }
	echo none
}
