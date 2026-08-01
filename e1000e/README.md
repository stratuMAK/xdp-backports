# e1000e — Intel PRO/1000 PCIe Ethernet Driver (out-of-tree)

This directory contains the **upstream Intel e1000e Ethernet driver** extracted
from the Linux 6.18 kernel, set up as a **standalone out-of-tree kernel
module** with compatibility shims for Linux 6.1 through 6.18+.

The driver source is taken from:
```
drivers/net/ethernet/intel/e1000e/
```
in the Linux kernel tree (`torvalds/linux`, tag `v6.18`).

## Purpose

This out-of-tree driver now includes **native XDP support** for kernels
6.1 through 6.18+, following the same approach used in the sibling `macb-xdp`
driver in the parent directory.

### Why native XDP for e1000e?

For EtherCAT (and similar real-time Ethernet applications), the key advantage
of native XDP over the generic `xdp-skb` mode is **zero allocation in the
hot path**:

- **RX**: With native XDP + page_pool, no `netdev_alloc_skb()` is called per
  frame. Pages are pre-allocated from the page_pool at ring fill time and
  recycled via XDP verdicts (`XDP_REDIRECT` to AF_XDP socket).
- **TX**: With native XDP, no `sock_alloc_send_skb()` / `kfree_skb()` per
  frame. The UMEM descriptor goes directly to the HW TX ring.

Both paths become **alloc-free and deterministic** in the hot path —
eliminating SLUB allocator overhead and jitter from the EtherCAT cycle.

## Build Instructions

```sh
cd e1000e/
make
```

To build against a specific kernel version:

```sh
make KDIR=/lib/modules/<version>/build
```

To clean:

```sh
make clean
```

The built module is `e1000e_xdp.ko`. Load it with:

```sh
sudo insmod e1000e_xdp.ko
# or, if installed via DKMS
sudo modprobe e1000e_xdp
```

> **Note**: This out-of-tree module replaces the in-tree `e1000e` driver.
> Unload the in-tree module first if it is loaded:
> ```sh
> sudo rmmod e1000e
> ```

### Limitations

- **XDP requires MTU ≤ 1518** (no jumbo frames while a program is
  attached).  RX buffers are 4K page_pool pages with 256 bytes of XDP
  headroom, so the hardware segment size is capped at 2048 bytes;
  above MTU 1518 the driver assembles each frame from multiple
  segments, which single-buffer XDP cannot process.  Program attach at
  jumbo MTU and MTU changes into jumbo range with a program attached
  both fail cleanly.  Jumbo frames without XDP keep working (frames
  are chained from 2048-byte segments).

## Target Kernel Range

**Linux 6.1 – 6.18+**

The driver source is from v6.18, with local XDP and compat-layer updates
to handle API differences across the 6.1–6.18 range.

## Source Files

All files are based on upstream Linux v6.18, with XDP and compat-layer
modifications:

| File | Description |
|------|-------------|
| `netdev.c` | Main driver: probe/remove, RX/TX paths, NAPI |
| `ethtool.c` | ethtool interface |
| `ich8lan.c` | ICH8/ICH9/ICH10/PCH hardware variants |
| `80003es2lan.c` | 80003ES2LAN hardware variant |
| `82571.c` | 82571/82572/82573/82574/82583 hardware variants |
| `mac.c` | MAC operations |
| `manage.c` | Management (host interface) |
| `nvm.c` | EEPROM/NVM operations |
| `phy.c` | PHY operations |
| `param.c` | Module parameters |
| `ptp.c` | PTP hardware clock (PHC) |
| `e1000.h` | Main adapter header |
| `hw.h` | Hardware abstraction layer |
| `defines.h` | Hardware register bit definitions |
| `regs.h` | Hardware register offsets |
| `ich8lan.h` | ICH8LAN-specific definitions |
| `82571.h` | 82571-specific definitions |
| `80003es2lan.h` | 80003ES2LAN-specific definitions |
| `mac.h` | MAC operation declarations |
| `manage.h` | Management operation declarations |
| `nvm.h` | NVM operation declarations |
| `phy.h` | PHY operation declarations |
| `e1000e_trace.h` | Tracepoint definitions |
| `compat.h` | Kernel version compatibility shims |
| `Kbuild` | Out-of-tree build configuration |

## Reference

- Parent directory: macb-xdp out-of-tree module (same build pattern)
- Upstream reference: `drivers/net/ethernet/intel/e1000e/` in `torvalds/linux`
- EtherCAT master with XDP transport: `stratuMAK/ethercat`
