# XDP driver test plan

Validates the four out-of-tree drivers (genet, macb, e1000e, r8169) on
real hardware **without EtherCAT**: raw-Ethernet test traffic on
ethertype `0x88B5` plus small BPF programs exercise exactly the kernel
paths the EtherCAT master uses (native XDP RX, redirect-to-XSK in copy
mode, XSK TX kick), and additionally the XDP_TX / `ndo_xdp_xmit` paths.

## Topology and roles

Every test uses one **DUT** (the machine with the driver under test)
and one **PEER** (any Linux box with any NIC), connected back-to-back
or via the same switch.  The PEER needs only the `frametest` binary
from this directory — no special driver, no XDP.

Tests marked ⚠ interrupt or flood the DUT's link.  If that NIC is your
only way in, run them from the local console (or add a USB-ethernet /
WiFi management path).

## Prerequisites

DUT and PEER:

```bash
apt install build-essential clang libbpf-dev libxdp-dev linux-libc-dev \
            xdp-tools ethtool iperf3
cd testing && make
```

(`build-essential` supplies `make` and the `cc`/gcc toolchain the
userspace tools are built with; `clang` builds only the BPF objects.)

DUT: the matching `*_xdp` DKMS package installed and the module loaded
(verify with `ethtool -i IFACE` → `driver:` name, and
`lsmod | grep _xdp`).  Set these once per session:

```bash
IFACE=...           # DUT test interface
DUTMAC=$(cat /sys/class/net/$IFACE/address)
PEERIF=...          # on the peer
PEERMAC=...         # peer's MAC (needed on the DUT only for trafficgen)
```

All commands run as root.  Keep `dmesg -w` open in a spare terminal on
the DUT during every test — **any new WARN/BUG/Call Trace is a FAIL**
regardless of the traffic result.

---

## Test catalog

### T1 — Baseline (no XDP)

Sanity-check the link and tooling before involving XDP.

* PEER: `./frametest rx -i $PEERIF` and separately `iperf3 -s`
* DUT: `./frametest tx -i $IFACE -d $PEERMAC -s 60:1514 -t 60`
  then `iperf3 -c <peer-ip> -t 60` and `iperf3 -c <peer-ip> -R -t 60`

**Pass:** frametest `corrupt=0`; iperf3 near line rate both directions;
`nstat` shows no `InCsumErrors` growth on either side.

### T2 — Native attach + capability advertisement

```bash
xdp-loader features $IFACE
ip link set dev $IFACE xdp obj bpf/xdp_pass.bpf.o sec xdp
ip -d link show dev $IFACE     # must say "xdp", NOT "xdpgeneric"
ip link set dev $IFACE xdp off
```

**Pass:** features list shows `NETDEV_XDP_ACT_BASIC`, `REDIRECT` and
`NDO_XMIT`; attach lands in driver mode.

### T3 — RX integrity under XDP (the DMA-sync test)

The core regression test for the sync-window fixes: with `xdp_pass`
attached every frame crosses the page_pool + `bpf_prog_run_xdp` path,
and the peer-verified byte pattern catches any stale-cache corruption.

* DUT: attach `bpf/xdp_pass.bpf.o`; run `./frametest rx -i $IFACE`
* PEER: `./frametest tx -i $PEERIF -d $DUTMAC -s 34:1514 -p 5000 -t 7200`

**Pass:** `corrupt=0`, `short=0`, received count ≈ sent count (small
loss at high pps is acceptable; corruption is not).
**Duration:** ≥ 2 h on the non-coherent platforms (RPi4/RPi5) — the
original genet bug fired every 2–8 min, so 2 h gives comfortable
margin; overnight for a certification run.

### T3j — MTU / packet-split matrix (e1000e only)

XDP here is fenced to single-buffer frames, and the fence has two
halves that must both hold: `e1000e_xdp()` refuses to attach when the
RX ring is in packet-split (PS) mode or when the MTU is above 1518
(`ETH_FRAME_LEN + ETH_FCS_LEN`), and `e1000_change_mtu()` refuses to
go above 1518 while a program is attached.  Inside the fence the live
path is the **1501–1518 window**: there `e1000_setup_rctl()` would pick
PS (LPE is set, `pages == 1`), and an attached program forces
`rx_ps_pages = 0` so the page_pool cleaner keeps the ring — that is the
PS bypass this test has to prove.

Ordering matters: PS state is only recomputed on a ring reconfigure, so
a program can *only* enter the window by being attached at MTU 1500 and
having the MTU raised afterwards.

Set the peer MTU along with the DUT's in every step below.

1. **Fence, attach side.** With no program attached:

   ```bash
   ip link set dev $IFACE mtu 9000
   ip link set dev $IFACE xdp obj bpf/xdp_pass.bpf.o sec xdp   # must fail
   ip link set dev $IFACE mtu 1504
   ip link set dev $IFACE xdp obj bpf/xdp_pass.bpf.o sec xdp   # must fail
   ```

   Both must be refused with `Error: e1000e_xdp: XDP not supported with
   packet-split RX mode` (EOPNOTSUPP).  On 4K-page hosts every MTU
   above 1500 is a PS MTU, so this is the message that fires; the
   `XDP not supported at jumbo MTU` message is only reachable where PS
   is off (PAGE_SIZE > 16K) — see the coverage gaps.

2. **Fence, MTU side.**  Back at MTU 1500, attach `xdp_pass`, start a
   T3 stream, then under load:

   ```bash
   ip link set dev $IFACE mtu 2500     # must fail
   ip link set dev $IFACE mtu 9000     # must fail
   ```

   Both must be refused (EINVAL, `MTU > 1518 not supported with an XDP
   program attached.` in dmesg), the MTU must still read 1500, the
   stream must keep running clean and `ip -d link` must still show
   driver-mode `xdp`.

3. **PS bypass (the live path).**  With `xdp_pass` attached at MTU
   1500, raise into the window under load and run the integrity
   stream at each stop:

   ```bash
   ip link set dev $IFACE mtu 1504     # peer likewise
   # PEER: ./frametest tx -i $PEERIF -d $DUTMAC -s 34:1518 -p 5000 -t 300
   ip link set dev $IFACE mtu 1518
   # PEER: ./frametest tx -i $PEERIF -d $DUTMAC -s 34:1532 -p 5000 -t 300
   ```

   Then prove positively that PS did *not* take over: swap the program
   for `xdp_drop` (`ip -force link set dev $IFACE xdp obj
   bpf/xdp_drop.bpf.o sec xdp`) and re-run the peer's tx while
   `./frametest rx -i $IFACE` runs on the DUT — the DUT must receive
   **zero** 0x88B5 frames.  The PS cleaner has no XDP call site at all,
   so any frame arriving here means the bypass failed.

4. **MTU churn while attached and under load.**  With `xdp_pass`
   attached and a T3 stream running, cycle 1500 → 1504 → 1518 → 1500
   five times (this is a full ring teardown/refill with a program
   attached).  Driver mode and `corrupt=0` after every step.

5. **Jumbo without XDP (PS-path regression).**  Detach, `mtu 9000` on
   both sides, run T3 with `-s 1000:9000 -t 600`, then return to 1500.
   The fork's page_pool RX work must not have disturbed the legacy PS
   cleaner, which is what jumbo traffic actually uses on this hardware.

**Pass:** both fences refuse cleanly (no oops, interface fully usable
afterwards), `corrupt=0` in every stream, `xdp_drop` really drops in
the window, driver mode retained across all MTU changes, dmesg clean.

**Note (expected, not a bug):** after a detach inside the window the
ring stays in the bypassed non-PS configuration until the next
reconfigure, so an immediate re-attach at MTU 1504 succeeds.  After
`ip link set dev $IFACE down; ... up` or any MTU change without a
program, PS is back and step 1's refusal applies again.

### T4 — XDP_DROP stress ⚠

* DUT: attach `bpf/xdp_drop.bpf.o` (drops only ethertype 0x88B5)
* PEER: `./frametest tx -i $PEERIF -d $DUTMAC -s 60 -p 100000 -t 600`

**Pass:** DUT stays responsive; `ip -s link` rx counters climb with no
error counters; memory steady (`free -m` before/after); clean dmesg.

### T5 — XDP_TX echo (TX-path correctness)

* DUT: attach `bpf/xdp_echo.bpf.o`
* PEER, three runs:
  1. **First contact:** `./frametest echo -i $PEERIF -d $DUTMAC -s 100 -n 100 -p 100`
     — on macb, the *first* echoed frame already proves the TX
     completion-loop fix (pre-fix: hard lockup).
  2. **Runt sweep (padding/FCS):** `-s 34:60 -p 2000 -t 300` — every
     size 34..59 must come back; a frame the DUT fails to pad/FCS
     correctly is dropped by the peer NIC as a runt/FCS error and
     counts as loss.
  3. **Full sweep:** `-s 34:1514 -p 5000 -t 1800`.
* **Concurrency variant:** repeat run 3 while the DUT also uploads:
  `iperf3 -c <peer-ip> -t 1800` — stack TX and XDP_TX now share the
  ring (locking, cur_tx publish, BQL interaction).

**Pass:** `corrupt=0` and `lost=0` (a handful of losses at the very
start/end of a run are tolerable; systematic loss of *short* sizes
means the padding path is broken).  After the run, TX still works
(`ping` peer) — a stuck queue here indicates a BQL accounting bug.

### T6 — AF_XDP echo (the EtherCAT-transport analog)

* DUT: `./xsk_echo -i $IFACE` (attaches `bpf/xdp_xsk.bpf.o` in DRV
  mode, binds XSK copy-mode on queue 0)
* PEER: `./frametest echo -i $PEERIF -d $DUTMAC -s 34:1514 -p 5000 -t 3600`

**Pass:** `corrupt=0`, `lost≈0`, RTT stable (no multi-ms outliers on an
idle DUT).  This is the closest EtherCAT-free stand-in for the field
workload; a long soak here is the strongest general result.

### T7 — Attach/detach churn

```bash
scripts/attach_detach_loop.sh $IFACE 100 <peer-ip>
```

**Pass:** script reports PASS (program swap in place, driver mode every
iteration, clean dmesg).

### T8 — Down/up under `ndo_xdp_xmit` load ⚠

`xdp-trafficgen` injects frames through the kernel's XDP live-frame
mode, i.e. straight into the driver's `ndo_xdp_xmit` — no second NIC
needed.  It also only works at all when `NDO_XMIT` is advertised
(pre-`xdp_features` it fails with EOPNOTSUPP, so this doubles as a T2
cross-check).  Note there is no `--pps`/rate-limit option — `udp` mode
always sends as fast as the live-frame loop and the driver allow.

```bash
# functional first: peer counts frames arriving at line rate
xdp-trafficgen udp $IFACE --dst-mac $PEERMAC --dst-addr fe80::2
# then the teardown race test:
scripts/updown_under_load.sh $IFACE $PEERMAC 20
```

**Pass:** script PASS; no oops/WARN while the link bounces under
injection (validates the ENETDOWN guards and ring-teardown quiescing).

**If `xdp-trafficgen` fails to load** with `libbpf: prog
'tp_xdp_redirect_map_err': failed to find kernel BTF type ID of
'xdp_redirect_map_err'`: this is a version mismatch between the
installed `xdp-tools` and the kernel, not a driver bug. Upstream Linux
removed the `xdp_redirect_map`/`xdp_redirect_map_err` tracepoints in
2025 (they were dead code, superseded by `xdp_redirect`/
`xdp_redirect_err`); `xdp-tools` releases up to and including Debian's
packaged 1.5.4 still probe for the old tracepoint in the `xdp_sample`
skeleton that `xdp-trafficgen` always loads, so it fails outright on
any kernel that has dropped it (current Raspberry Pi kernels
included — confirm with `ls /sys/kernel/tracing/events/xdp/ | grep
redirect_map`, which comes up empty). `updown_under_load.sh` detects
this and reports SKIP rather than FAIL. Until a fixed `xdp-tools`
package is available, run the DEVMAP-based stand-in instead — same
`ndo_xdp_xmit` path, no BTF/tracepoint dependency:

```bash
# on the peer, run for the duration of the test:
PEER# ./frametest tx -i $PEERIF -d $DUTMAC -s 34:1514 -p 50000
# on the DUT:
scripts/updown_under_load_selfgen.sh $IFACE 20
```

### T9 — Module reload churn ⚠

```bash
scripts/module_reload_loop.sh $IFACE <genet_xdp|macb_xdp|e1000e_xdp|r8169_xdp> 10
```

**Pass:** script PASS — in particular no `page_pool` leak warnings at
unload (these fire if any RX/TX path leaked pool pages during the
earlier tests, so run T9 **last**).

### T10 — e1000e MSI-X suite (82574 machine only)

The only hardware that runs the new TX-completion-via-NAPI routing.

```bash
modprobe -r e1000e_xdp
modprobe e1000e_xdp IntMode=2          # request MSI-X
grep $IFACE /proc/interrupts           # expect 3 vectors: rx, tx, other
```

1. **skb-path regression** (the routing change affects plain traffic
   too): `iperf3` both directions 30 min; small-packet TX flood
   (`./frametest tx -i $IFACE -d $PEERMAC -s 60 -p 50000 -t 600`);
   watch for TX watchdog /
   stalls; verify the queue drains:
   `cat /sys/class/net/$IFACE/queues/tx-0/byte_queue_limits/inflight`
   returns to 0 after load.
2. **XDP TX under MSI-X:** repeat T5 and T8 — pre-fix these return XDP
   frames from hardirq (splat/corruption); post-fix clean.
3. Repeat 1–2 with `IntMode=1` (MSI) as a behavioral control.

**Pass:** no watchdog, no BQL stall, identical T5/T8 results in both
interrupt modes.

### T11 — Non-XDP / ethtool feature matrix

The page_pool RX path is active in these forks **even with no XDP
program attached**, so plain-traffic behavior under feature toggles is
first-class coverage, not just regression courtesy.  Run each toggle
while a T3-style integrity stream is flowing (no XDP attached, then a
spot-check with `xdp_pass` attached), and verify: the toggle succeeds
(or refuses cleanly), the stream stays `corrupt=0`, counters stay
consistent, dmesg stays clean.

All drivers:

```bash
ethtool -K $IFACE rx-checksum off && sleep 5 && ethtool -K $IFACE rx-checksum on
ip link set dev $IFACE promisc on && sleep 5 && ip link set dev $IFACE promisc off
ethtool -A $IFACE rx off tx off; ethtool -A $IFACE rx on tx on   # if supported
```

genet: the `rx-checksum` toggle matters — the RXCSUM readout comes from
the RSB, the exact region the sync fix rescued.  Verify with an iperf3
TCP run in each state plus `nstat | grep InCsumErrors`.

e1000e / r8169 (length-handling interplay with the new clamps):

```bash
ethtool -K $IFACE rx-fcs on    # frames now carry FCS; frametest must stay clean
ethtool -K $IFACE rx-all on    # accept bad frames; expect no corruption of good ones
ethtool -K $IFACE rx-all off; ethtool -K $IFACE rx-fcs off
```

macb (both branches of the new pad+FCS+`TX_NOCRC` path):

```bash
ethtool -k $IFACE | grep tx-checksum      # note the active csum feature
ethtool -K $IFACE tx-checksum-ip-generic off
# rerun T5 runt sweep (-s 34:60): HW pad/CRC branch
ethtool -K $IFACE tx-checksum-ip-generic on
# rerun T5 runt sweep: SW pad+FCS+TX_NOCRC branch
```

e1000e extras:

```bash
ethtool -t $IFACE              # offline self-test: registers, EEPROM,
                               # interrupt, loopback (link drops briefly);
                               # loopback exercises TX+RX rings peer-free
ethtool -G $IFACE rx 512 tx 512   # ring resize with xdp_pass attached + traffic
ethtool -G $IFACE rx 256 tx 256
ethtool -C $IFACE rx-usecs 50; ethtool -C $IFACE rx-usecs 3   # during T10 too
```

**Pass:** every toggle round-trips, streams stay clean in both states,
`ethtool -t` reports PASS on all sub-tests, and after `-G` the ring
comes back with XDP still in driver mode.

### T12 — Link, speed and autonegotiation (no XDP)

1. **Plain link flap:** `for i in $(seq 20); do ip link set dev $IFACE down;
   sleep 1; ip link set dev $IFACE up; sleep 3; done` with a background
   ping — link must return every cycle; dmesg clean.  ⚠ console.
2. **Physical cable pull:** once per card, under traffic.  Reconnect
   must renegotiate and resume within seconds.
3. **Speed matrix:** for each of 1000/100/10 (skip 10 where
   unsupported).  Record the starting point first, so the restore at
   the end is exact:

   ```bash
   ethtool $IFACE > /tmp/t12-baseline.txt   # note "Advertised link modes"
   ```

   **1000BASE-T cannot be forced.**  IEEE 802.3 clause 40 resolves the
   master/slave roles inside autonegotiation, so gigabit only exists
   with autoneg *on*; `ethtool -s $IFACE speed 1000 duplex full autoneg
   off` is not a valid request.  phylib accepts it, `genphy_setup_forced`
   writes the BMCR bits, and the PHY then links at whatever parallel
   detection with the (still autonegotiating) partner produces — 10/Half
   typically, sometimes 100/Full, varying run to run.  That is the
   expected outcome of an invalid request, **not** a driver failure.
   Restrict the advertisement instead:

   ```bash
   ethtool -s $IFACE autoneg on advertise 0x020   # 1000baseT/Full only
   sleep 5; ethtool $IFACE | grep -E "Speed|Duplex|Link"
   ```

   For 100 and 10, forcing is valid — but force **both ends
   identically**.  A forced side facing an autonegotiating side falls
   back to parallel detect, which always yields half duplex: the
   duplex mismatch that follows shows up as loss and late collisions in
   the integrity run and looks like a driver bug.

   ```bash
   # DUT and PEER, same command on both:
   ethtool -s $IFACE speed $S duplex full autoneg off
   sleep 5; ethtool $IFACE | grep -E "Speed|Duplex|Link"
   # short T3 integrity run at this speed, then restore both ends:
   ethtool -s $IFACE autoneg on advertise <mask from the baseline>
   ```

   At 10 Mb/s keep the T3 rate well under the link (`-p 500`); packet
   loss from overrunning a 10 Mb link is not a finding, corruption is.

   **Pass:** the link comes up at 1000/Full with the restricted
   advertisement and at each *validly* forced speed, `dmesg` reports the
   matching `Link is Up - <speed>/<duplex>` each time, integrity clean,
   and the baseline advertisement restores 1000/Full at the end.
4. **Optional — kernel `forwarding/ethtool.sh`:** the kernel's
   autoneg/forced-speed combination suite needs *two connected netdevs
   on one host* — usable if you give a PC a second (e.g. USB) NIC cabled
   to the DUT port.  From a kernel source tree matching the running
   kernel: `tools/testing/selftests/net/forwarding/`, set `NETIFS` per
   its README, run `ethtool.sh` and `ethtool_extended_state.sh`.

### T13 — Kernel selftests: `drivers/net` (real-hardware suite)

The kernel's own NIC test suite (used by netdev CI) runs against real
hardware with a peer over SSH — exactly this plan's topology.  From a
kernel source tree **matching the running kernel** (Debian:
`apt source linux`, or the rpi kernel git at the right tag):

```bash
# csum.py runs a helper binary on BOTH ends and only the source ships
# with the tree - build it first, or the test dies in scp with
# 'stat local ".../net/lib/csum": No such file or directory':
make -C tools/testing/selftests/net/lib

cd tools/testing/selftests/drivers/net
# authoritative setup doc: README.rst in this directory
export NETIF=$IFACE
export LOCAL_V4=<dut-ip> REMOTE_V4=<peer-ip>
export REMOTE_TYPE=ssh REMOTE_ARGS=root@<peer-ip>
./ping.py
./stats.py           # ethtool -S vs rtnl consistency
./queues.py
cd hw
./csum.py            # checksum offload correctness (genet RSB readout!)
./pp_alloc_fail.py   # injected page_pool alloc failures
./rss_ctx.py         # will skip on single-queue NICs - fine
```

Notes:

* Run the scripts with `sudo -E`, not plain `sudo`: the `NETIF`/`REMOTE_*`
  exports have to survive into the test, otherwise the harness falls
  back to `netdevsim` (and then fails on `modprobe netdevsim` if the
  kernel doesn't ship it) and tests nothing.
* The peer side must be **root** (`REMOTE_ARGS=root@<peer-ip>`): the
  remote halves open raw/packet sockets.  Install an SSH key first
  (`ssh-copy-id root@<peer-ip>`) - every remote step spawns a fresh
  `ssh`/`scp`, so password auth means dozens of prompts and timeouts.
* If the SSH control path runs over `$NETIF` itself, skip the tests
  that reconfigure or down the link (`stats.py::check_down`) or give
  the peer a second management path.
* **Expected FAIL on e1000e: `stats.check_pause`** ("driver does not
  report stats").  The test asks for ethtool *pause statistics*, which
  the kernel only emits if the driver implements
  `ethtool_ops.get_pause_stats`; e1000e implements `get_pauseparam` /
  `set_pauseparam` only (`e1000e/ethtool.c`), upstream included, so
  the `stats` nest is absent and the assert fails.  Not a backport
  regression and unrelated to XDP - confirm with the in-tree driver
  (`modprobe -r e1000e_xdp && modprobe e1000e`), which fails
  identically.  The qstats SKIPs in the same run have the same root
  (e1000e has no `netdev_stat_ops`) and are equally expected.
* `pp_alloc_fail.py` is the highlight: it *deterministically* drives
  the RX refill-failure paths (genet's refill `break`, r8169's
  NULL-page skip) that are otherwise only reachable under real OOM.
  Requires kernel error-injection support
  (`CONFIG_FUNCTION_ERROR_INJECTION` + failslab/debugfs); check
  availability first, and expect to enable it via a custom kernel on
  the Pis if the stock config lacks it.
* Tests report SKIP when a capability is missing — SKIP is fine, FAIL
  and kernel splats are not.
* Run once without XDP and once with `xdp_pass` attached.

---

## Hardware matrix

| Machine | Driver | Kernel/OS notes | Tests |
|---|---|---|---|
| RPi4, Pi OS 64-bit | genet | field platform (non-coherent DMA) | T1–T9 (no T3j/T10) |
| RPi4, Pi OS 32-bit + `arm_64bit=0` | genet | **true 32-bit armv7 kernel** — also `make` all four drivers here for armhf build coverage | T1–T3, T5, T7 (reduced) |
| RPi5, Pi OS 64-bit | macb | non-coherent DMA; all new macb TX fixes | T1–T9 (no T3j/T10) |
| RPi5, Pi OS 32-bit | macb | ⚠ runs a **64-bit kernel** (no 32-bit Pi5 kernel exists) — kernel coverage identical to 64-bit; only worth a T1/T3 smoke for the armhf userland | T1, T3 short |
| PC, 82574 (amd64) | e1000e | the MSI-X machine | T1–T9 + **T10** |
| PC, I219-V (amd64) | e1000e | fleet-representative, MSI mode | T1–T9 incl. T3j |
| PC, RTL8111/8168 rev 19 (amd64) | r8169 | first: `dmesg \| grep -i "XID"` and note the driver's detected chip — the short-frame padding path is active only on `RTL_GIGA_MAC_VER_34` and `VER_61+`; record which one this card is | T1–T9 |

Per-card execution order: T1 → T2 → T3(soak) → T4 → T5 → T6(soak) →
T7 → T8 → T11 → T12 → [T3j/T10 where applicable] → T9 last.  T13 is
independent and can run on a separate day (it reconfigures addresses).

## Traceability: fix → test that would catch its regression

| Commit | Fix | Caught by |
|---|---|---|
| 9da32de | genet RX sync-for-CPU window | T3 on RPi4 (pre-fix: corruption within minutes) |
| 8b7e885 | genet TSB, TX lock, unmap, double-free | T5 on RPi4 (pre-fix: 100 % mangled echoes), T8 |
| 7ee1be2 + per-driver | xdp_features advertisement | T2, T8 (both the trafficgen and selfgen variants need NDO_XMIT) |
| d469a05 | r8169 sync/max_len/cur_tx barrier/skb=NULL/NULL-page/padding/ENETDOWN/rxq-unreg/len clamp | T3, T5 (runts; XDP-only completions hit the skb=NULL path), T5-concurrency (barrier), T8, T9 |
| 7998ed7 | e1000e sync/EOP-hoist/jumbo offsets/PS bypass/pad17/DOWN check | T3, T3j (PS bypass + both MTU fences), T5 (runts), T8; the jumbo-cleaner offsets are not reachable on 4K-page hosts — see gaps |
| 723a687 | macb completion-loop lockup, kick_tx deadlock, sync-for-device, double-free, BQL, len clamp | T5 run 1 (lockup), T5-concurrency (deadlock, probabilistic), T5/T6 (sync-for-device: corrupt echoes), post-T5 ping (BQL) |
| 1a7458d | e1000e TX completion via NAPI | T10 |
| 5d0ec9c | macb pad+soft-FCS+TX_NOCRC | T5 runt sweep on RPi5; T11 csum-off/on pair covers both branches |
| 699c989 | macb RBOF = 0 scheme | T1/T3 on RPi5 (any correct RX proves it) |
| 630aea2 | genet refill-failure `break` | T13 `pp_alloc_fail.py` (deterministic), memory-pressure variant |
| d469a05 (part) | r8169 NULL-page skip after refill failure | T13 `pp_alloc_fail.py` (deterministic) |

## Known coverage gaps

* **`NET_IP_ALIGN != 0` runtime** (macb design-B path): needs a 32-bit
  ARM *kernel* with a GEM — the Pi 5 has none.  Only armhf
  *build* coverage (via the RPi4 32-bit kernel machine) is possible
  with current hardware.
* **e1000e jumbo cleaner** (`e1000_clean_jumbo_rx_irq`: multi-segment
  offsets, EOP gating): not reachable on any machine in the matrix.
  With no program attached, `e1000_setup_rctl()` picks packet-split for
  every MTU > 1500 as long as `PAGE_SIZE <= 16384`, and a program can
  never be attached above MTU 1518 — so the chained-buffer cleaner only
  runs on hosts with PAGE_SIZE > 16K.  T3j step 5 covers jumbo traffic
  on the PS path instead; the jumbo cleaner itself stays untested until
  such a host exists (a 64K-page arm64 box with an e1000e NIC).
* **r8169 short-frame padding**: only exercised if the rev-19 card's
  `mac_version` is 34 or ≥ 61 (record it during T1).
* **e1000e 82583** and MSI-X on PCH parts: hardware doesn't exist /
  doesn't support it.
* **macb kick_tx deadlock**: T5-concurrency triggers it only
  probabilistically; deterministic proof needs a lockdep kernel (below).
* **`forwarding/ethtool.sh` (T12.4)** needs two connected netdevs on one
  host — only covered where a PC gets a second NIC cabled to the DUT
  port.
* **`pp_alloc_fail.py` (T13)** depends on kernel error-injection
  support; on stock Pi OS / Debian kernels this may require a custom
  kernel build.

## Optional deep checks (custom debug kernel)

Once per driver family, on a self-built kernel with
`CONFIG_DMA_API_DEBUG=y`, `CONFIG_PROVE_LOCKING=y`,
`CONFIG_DEBUG_KMEMLEAK=y`: run T3 + T5 + T6 for ~30 min each.  This
certifies the sync-window/direction changes definitively and turns the
probabilistic lock findings into deterministic ones.

Memory-pressure variant (stock kernel): run T3/T4 while
`stress-ng --vm 2 --vm-bytes 75% --timeout 600` squeezes the allocator —
exercises the RX refill-failure paths (genet refill `break`, r8169
NULL-page skip).  Pass: recoverable RX stalls at most, no crash, RX
resumes when pressure stops.
