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
apt install clang libbpf-dev libxdp-dev linux-libc-dev xdp-tools \
            ethtool iperf3
cd testing && make
```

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

### T3j — Jumbo / MTU-change variant (e1000e only)

Exercises the jumbo cleaner (offset fixes, EOP gating) and the
packet-split bypass: on 4K-page x86 the jumbo cleaner is only selected
when a program is attached (PS is forced off then).

* DUT: attach `xdp_pass`, then `ip link set dev $IFACE mtu 2500`
  (peer MTU likewise); run T3 with `-s 1000:2400 -t 600`.
* Then change MTU **while attached and under load**: 2500 → 1500 →
  9000 → 1500.  Repeat a short T3 at each step.

**Pass:** `corrupt=0` at every MTU; frames > 1514 arrive intact (proves
XDP still active, i.e. PS-mode did not silently take over).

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
cross-check).

```bash
# functional first: peer counts ~50k pps arriving
xdp-trafficgen udp $IFACE --dst-mac $PEERMAC --dst-addr fe80::2 --pps 50000
# then the teardown race test:
scripts/updown_under_load.sh $IFACE $PEERMAC 20
```

**Pass:** script PASS; no oops/WARN while the link bounces under
injection (validates the ENETDOWN guards and ring-teardown quiescing).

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
   (`./frametest tx -s 60 -p 50000 -t 600`); watch for TX watchdog /
   stalls; verify the queue drains:
   `cat /sys/class/net/$IFACE/queues/tx-0/byte_queue_limits/inflight`
   returns to 0 after load.
2. **XDP TX under MSI-X:** repeat T5 and T8 — pre-fix these return XDP
   frames from hardirq (splat/corruption); post-fix clean.
3. Repeat 1–2 with `IntMode=1` (MSI) as a behavioral control.

**Pass:** no watchdog, no BQL stall, identical T5/T8 results in both
interrupt modes.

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
T7 → T8 → [T3j/T10 where applicable] → T9 last.

## Traceability: fix → test that would catch its regression

| Commit | Fix | Caught by |
|---|---|---|
| 9da32de | genet RX sync-for-CPU window | T3 on RPi4 (pre-fix: corruption within minutes) |
| 8b7e885 | genet TSB, TX lock, unmap, double-free | T5 on RPi4 (pre-fix: 100 % mangled echoes), T8 |
| 7ee1be2 + per-driver | xdp_features advertisement | T2, T8 (trafficgen needs NDO_XMIT) |
| d469a05 | r8169 sync/max_len/cur_tx barrier/skb=NULL/NULL-page/padding/ENETDOWN/rxq-unreg/len clamp | T3, T5 (runts; XDP-only completions hit the skb=NULL path), T5-concurrency (barrier), T8, T9 |
| 7998ed7 | e1000e sync/EOP-hoist/jumbo offsets/PS bypass/pad17/DOWN check | T3, T3j, T5 (runts), T8 |
| 723a687 | macb completion-loop lockup, kick_tx deadlock, sync-for-device, double-free, BQL, len clamp | T5 run 1 (lockup), T5-concurrency (deadlock, probabilistic), T5/T6 (sync-for-device: corrupt echoes), post-T5 ping (BQL) |
| 1a7458d | e1000e TX completion via NAPI | T10 |
| 5d0ec9c | macb pad+soft-FCS+TX_NOCRC | T5 runt sweep on RPi5 |
| 699c989 | macb RBOF = 0 scheme | T1/T3 on RPi5 (any correct RX proves it) |

## Known coverage gaps

* **`NET_IP_ALIGN != 0` runtime** (macb design-B path): needs a 32-bit
  ARM *kernel* with a GEM — the Pi 5 has none.  Only armhf
  *build* coverage (via the RPi4 32-bit kernel machine) is possible
  with current hardware.
* **r8169 short-frame padding**: only exercised if the rev-19 card's
  `mac_version` is 34 or ≥ 61 (record it during T1).
* **e1000e 82583** and MSI-X on PCH parts: hardware doesn't exist /
  doesn't support it.
* **macb kick_tx deadlock**: T5-concurrency triggers it only
  probabilistically; deterministic proof needs a lockdep kernel (below).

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
