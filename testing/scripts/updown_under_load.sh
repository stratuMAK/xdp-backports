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

# Per-run private control files (mktemp): a stale stop file from an
# earlier hard-killed run can no longer silence the generator, and
# concurrent runs don't collide.
RUNDIR=$(mktemp -d /tmp/xdptest.updown.XXXXXX) || die "mktemp failed"
STOPFILE=$RUNDIR/stop
GENFAIL=$RUNDIR/genfail
GEN_PGID=""

cleanup() {
	touch "$STOPFILE"
	if [ -n "$GEN_PGID" ]; then
		# kill the whole generator process group, so the running
		# xdp-trafficgen goes too (not just the wrapper loop),
		# and wait until it is really gone
		kill -- "-$GEN_PGID" 2>/dev/null
		for _ in $(seq 1 50); do
			kill -0 -- "-$GEN_PGID" 2>/dev/null || break
			sleep 0.1
		done
		kill -KILL -- "-$GEN_PGID" 2>/dev/null
	fi
	wait 2>/dev/null
	rm -rf "$RUNDIR"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

dmesg_baseline

# Pre-flight: the generator must survive with the link up, otherwise
# the whole test would flap an idle link and "pass" vacuously.
# GNU timeout exits 124 iff the command was still running at the limit.
# capture stdout *and* stderr: libbpf/xdp-tools log to stderr, but the
# skip detection below must not depend on that staying true.
preflight_out=$(timeout 2 xdp-trafficgen udp "$IFACE" --dst-mac "$DSTMAC" \
	--dst-addr fe80::2 2>&1)
preflight_rc=$?
if [ "$preflight_rc" -ne 124 ]; then
	# xdp-trafficgen's bundled xdp_sample skeleton loads a tp_btf
	# program against the xdp_redirect_map_err tracepoint, which
	# upstream removed from the kernel in 2025 (merged into
	# xdp_redirect_err).  Any xdp-tools build older than that fix
	# (e.g. Debian's 1.5.4) then fails to load on any kernel new
	# enough to have dropped it -- a tool/kernel version mismatch,
	# unrelated to the driver under test.  SKIP instead of
	# misreporting FAIL; use updown_under_load_selfgen.sh instead.
	if printf '%s\n' "$preflight_out" | grep -q "xdp_redirect_map_err"; then
		echo "SKIP: xdp-trafficgen can't load (kernel dropped the xdp_redirect_map_err tracepoint xdp-tools still probes for) - use updown_under_load_selfgen.sh instead" >&2
		exit 0
	fi
	die "xdp-trafficgen exits immediately on $IFACE (run it by hand to see why) - no load would be applied"
fi

# Generator loop in its own session/process group (setsid), so the EXIT
# trap can kill trafficgen itself and not only the wrapper shell.
# Restarting on exit is expected (trafficgen dies when the link drops),
# but 50 consecutive sub-second lifetimes cannot be explained by the
# ~1.5 s flap cycle: the generator is broken, flag it and bail out.
# shellcheck disable=SC2016 # $-expansion happens in the child, on purpose
setsid bash -c '
	stopfile=$1 genfail=$2 pgidfile=$3 iface=$4 dstmac=$5
	# we are the session leader, so $$ == the process group to kill
	echo "$$" > "$pgidfile"
	rapid=0
	while [ ! -e "$stopfile" ]; do
		t0=$SECONDS
		xdp-trafficgen udp "$iface" --dst-mac "$dstmac" \
			--dst-addr fe80::2 >/dev/null 2>&1
		if [ $((SECONDS - t0)) -ge 1 ]; then
			rapid=0
		else
			rapid=$((rapid + 1))
			if [ "$rapid" -ge 50 ]; then
				touch "$genfail"
				exit 1
			fi
		fi
		sleep 0.2
	done
' xdptest-gen-loop "$STOPFILE" "$GENFAIL" "$RUNDIR/pgid" "$IFACE" "$DSTMAC" &

# $! is not necessarily the new process group id (setsid forks if its
# caller already leads a group), so take the pgid the wrapper reports
for _ in $(seq 1 50); do
	[ -s "$RUNDIR/pgid" ] && break
	sleep 0.1
done
[ -s "$RUNDIR/pgid" ] || die "load generator failed to start"
GEN_PGID=$(cat "$RUNDIR/pgid")

gen_ok() {
	if [ -e "$GENFAIL" ]; then
		die "xdp-trafficgen keeps dying instantly - link flapped without load, aborting"
	fi
	kill -0 -- "-$GEN_PGID" 2>/dev/null ||
		die "load generator loop died unexpectedly"
}

for i in $(seq 1 "$CYCLES"); do
	sleep 1
	gen_ok
	ip link set dev "$IFACE" down
	sleep 0.5
	ip link set dev "$IFACE" up
	printf '\rdown/up %d/%d' "$i" "$CYCLES"
done
echo
sleep 2
gen_ok
# after the final link-up the generator must settle into a steady run:
# require one xdp-trafficgen invocation to survive >= 1 s
GEN_STEADY=0
for _ in $(seq 1 10); do
	TG_PID=$(pgrep -g "$GEN_PGID" -x xdp-trafficgen | head -n1 || true)
	if [ -n "$TG_PID" ]; then
		sleep 1
		kill -0 "$TG_PID" 2>/dev/null && { GEN_STEADY=1; break; }
	else
		sleep 1
	fi
done
[ "$GEN_STEADY" = 1 ] ||
	die "xdp-trafficgen not running steadily after the final link-up - load during the test is doubtful"

dmesg_check || die "kernel complained during down/up under ndo_xdp_xmit load"
echo "PASS: $CYCLES down/up cycles under redirect load clean"
