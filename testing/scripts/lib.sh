# SPDX-License-Identifier: GPL-2.0
# shellcheck shell=bash
# Shared helpers for the local DUT stress scripts.  Source, don't run.

set -u

TESTDIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

die() { echo "FAIL: $*" >&2; exit 1; }

need_root() { [ "$(id -u)" = 0 ] || die "run as root"; }

# Record a dmesg baseline; dmesg_check later fails on new WARN/BUG/oops
# or page_pool leak complaints.
#
# The baseline is a unique marker line logged into the kernel ring
# buffer via /dev/kmsg (needs root, which the tests require anyway):
# unlike a line count it survives ring-buffer wrap-around during long
# soaks.  dmesg_check scans everything after the LAST occurrence of the
# marker; if the buffer wrapped past the marker it falls back to
# scanning the whole buffer (and says so) rather than passing silently.
XDPTEST_DMESG_MARKER=""

dmesg_baseline() {
	XDPTEST_DMESG_MARKER="xdptest-dmesg-baseline-$$-$(date +%s%N)"
	echo "$XDPTEST_DMESG_MARKER" > /dev/kmsg ||
		die "cannot write baseline marker to /dev/kmsg"
}

dmesg_check() {
	local buf bad
	buf=$(dmesg)
	if [ -n "$XDPTEST_DMESG_MARKER" ]; then
		if printf '%s\n' "$buf" | grep -qF "$XDPTEST_DMESG_MARKER"; then
			# keep only the lines after the last marker
			buf=$(printf '%s\n' "$buf" | awk \
				-v m="$XDPTEST_DMESG_MARKER" \
				'index($0, m) { out = ""; next }
				 { out = out $0 "\n" }
				 END { printf "%s", out }')
		else
			echo "WARNING: dmesg baseline marker lost (ring buffer wrapped); scanning the full buffer" >&2
		fi
	fi
	bad=$(printf '%s\n' "$buf" | grep -iE \
		"WARNING|BUG:|Oops|Call Trace|page_pool.*leak|watchdog|deadlock|scheduling while atomic" \
		|| true)
	if [ -n "$bad" ]; then
		echo "---- suspicious kernel messages ----" >&2
		echo "$bad" >&2
		return 1
	fi
	return 0
}

# Fresh attach: fails if a program is already attached.  iproute2 sets
# XDP_FLAGS_UPDATE_IF_NOEXIST unless it is run as "ip -force", so the
# kernel rejects this with "XDP program already attached" whenever
# something is still loaded.  That strictness is wanted here - it turns
# a leftover or a failed detach into a visible error instead of a
# silent overwrite.
xdp_attach() { # iface obj
	ip link set dev "$1" xdp obj "$TESTDIR/bpf/$2" sec xdp ||
		die "native XDP attach of $2 on $1"
}

# Replace the running program in place (no detach in between).  Needs
# "ip -force" to drop XDP_FLAGS_UPDATE_IF_NOEXIST; the mode stays what
# it was, the kernel refuses a mode change here.
xdp_replace() { # iface obj
	ip -force link set dev "$1" xdp obj "$TESTDIR/bpf/$2" sec xdp ||
		die "native XDP replace by $2 on $1"
}

xdp_detach() { # iface
	ip link set dev "$1" xdp off || die "XDP detach on $1"
	[ "$(xdp_mode "$1")" = none ] ||
		die "XDP still attached on $1 after detach"
}

xdp_mode() { # iface -> prints driver|generic|none
	ip -d link show dev "$1" | grep -q " xdpgeneric " && { echo generic; return; }
	ip -d link show dev "$1" | grep -q " xdp " && { echo driver; return; }
	echo none
}
