# Version gates — verified reference

Every `LINUX_VERSION_CODE` gate in this tree, with the upstream release that
first carries the symbol and the header the check was made against. Verified
2026-08-01 against mainline tags v6.1…v6.19 (raw.githubusercontent.com/
torvalds/linux) and, where a backport matters, the stable tree at
git.kernel.org.

**"First upstream"** means: the symbol is absent at the previous tag and
present at this one. A gate must equal that number — one release off in either
direction produces either a redefinition clash or a missing declaration, and
neither shows up unless a build actually runs on that release.

## compat/compat.h

| Shim | Gate | First upstream | Verified in |
|---|---|---|---|
| `RUNTIME_PM_OPS` | `#ifndef` | ≤ 6.1 | `linux/pm.h` |
| `timer_container_of` | `#ifndef` | 6.16 | `linux/timer.h` |
| `netif_napi_set_irq` | `< 6.8` | 6.8 | `linux/netdevice.h` |
| `netdev_sw_irq_coalesce_default_on` | `< 6.2` | 6.2 | `linux/netdevice.h` |
| `netif_queue_set_napi`, `enum netdev_queue_type` | `< 6.8` | 6.8 | `linux/netdevice.h` |
| `kernel_ethtool_ts_info` | `< 6.11` | 6.11 | `linux/ethtool.h` |
| `kernel_hwtstamp_config` | `< 6.4` | 6.4 | `linux/net_tstamp.h` (header itself is new in 6.4) |
| `oot_ethtool_puts` | `< 6.8` | 6.8 | `linux/ethtool.h` |
| `ethtool_keee` | `< 6.9` | 6.9 | `linux/ethtool.h` |
| `diff_by_scaled_ppm`, `adjust_by_scaled_ppm` | `< 6.2` | 6.2 | `linux/ptp_clock_kernel.h` |
| `rgmii_clock` | `< 6.14` | 6.14 | `linux/phy.h` |
| `phy_disable_eee_mode` (upper) | `< 6.15` | 6.15, as a **static inline** | `linux/phy.h` |
| `phy_disable_eee_mode` (6.13..6.14, `phy_set_eee_broken`) | `< 6.15` | 6.13 (`eee_broken_modes` became a linkmode bitmap) | `linux/phy.h` |
| `phy_disable_eee_mode` (6.3..6.12, `supported_eee`/`advertising_eee`) | `< 6.13` | 6.3 (both members; the u32 `eee_broken_modes` of these kernels is cap1-only and cannot express 2500baseT, hence `supported_eee`) | `linux/phy.h` |
| `phy_disable_eee_mode` (lower bound) | `< 6.3` | no-op: neither member exists before 6.3 | `linux/phy.h` |
| `OOT_PCS_GET_STATE_NEG_MODE_ARG` | `≥ 6.14` | 6.14 | `linux/phylink.h` |
| page_pool header split | `≥ 6.6` | 6.6 | `net/page_pool/helpers.h` |
| `page_pool_dma_sync_for_cpu` | `< 6.10` | 6.10 | `net/page_pool/helpers.h` |
| `OOT_SET_XDP_FEATURES` | `≥ 6.3` | 6.3 | `linux/netdevice.h` |
| `OOT_PAGE_POOL_NAPI_INIT` (`params.napi`) | `≥ 6.4` | 6.4 | `net/page_pool.h` |
| `OOT_PAGE_POOL_SET_NETDEV` (`params.netdev`) | `≥ 6.8` | 6.8 | `net/page_pool/types.h` |
| `OOT_PLATFORM_REMOVE` (`.remove_new`) | `≥ 6.3` | 6.3 | `linux/platform_device.h` |
| `OOT_PLATFORM_REMOVE` (void `.remove`) | `≥ 6.11` | 6.11 | `linux/platform_device.h` |
| `disable_work`, `disable_work_sync`, `enable_work` | `< 6.10` | 6.10 | `linux/workqueue.h` |
| `netif_subqueue_completed_wake` | `< 6.4` + `#ifndef` | 6.4 | `net/netdev_queues.h` |
| `OOT_SET_PCPU_TSTATS` (`dev->pcpu_stat_type`) | `≥ 6.7` | 6.7 | `linux/netdevice.h` |
| `oot_netdev_wol_enabled` (`dev->ethtool`) | `< 6.11` | 6.11 | `linux/netdevice.h`, `linux/ethtool.h` |
| `PCI_IRQ_INTX` | `#ifndef` | 6.8 | `linux/pci.h` |
| `pcim_iomap_region` | `< 6.12` | 6.12 | `linux/pci.h` |
| `phy_support_eee` | `< 6.9` | 6.9 | `linux/phy.h` |

## genet/compat.h

| Shim | Gate | First upstream | Verified in |
|---|---|---|---|
| `oot_phydev_tx_lpi` (`phydev->enable_tx_lpi`) | `< 6.9` | 6.9; the `eee_enabled` fallback itself needs ≥ 6.3 (`#error` below that) | `linux/phy.h` |
| `OOT_UNIMAC_MDIO_SET_CLK` (`unimac_mdio_pdata.clk`) | `< 6.9` | 6.9 | `linux/platform_data/mdio-bcm-unimac.h` |
| `oot_net_dim` (`const struct dim_sample *`) | `< 6.13` | 6.13 | `linux/dim.h` |
| `oot_fixed_phy_register` (irq param dropped) | `< 6.16` | 6.16 | `linux/phy_fixed.h` |
| `struct bcmgenet_platform_data` | `__has_include` | header **removed** in 6.19 | `linux/platform_data/bcmgenet.h` |

## e1000e/compat.h

| Shim | Gate | First upstream | Verified in |
|---|---|---|---|
| `E1000E_SYSVAL_VIA_CONVERT_ART` | `< 6.11` | `CSID_X86_ART` 6.11; `convert_art_to_tsc()` removed 6.11 | `linux/clocksource_ids.h`, `asm/tsc.h` |
| `E1000E_CC_READ_CONST` | `< 6.17` | `cyclecounter.read` drops `const` in 6.17 | `linux/timecounter.h` |

## Driver-side gates

These are not in a compat header but are version gates all the same.

| Site | Gate | First upstream | Verified in |
|---|---|---|---|
| macb: phylink MAC EEE (`mac_enable_tx_lpi`, `lpi_interfaces`, …) | `≥ 6.14` | 6.14 | `linux/phylink.h` |
| e1000e: `.get_rxfh_fields`, `struct ethtool_rxfh_fields` | `≥ 6.17` | 6.17; `< 6.17` reports the same data through a `.get_rxnfc` (`ETHTOOL_GRXFH`) fallback | `linux/ethtool.h` |
| e1000e: `ndo_hwtstamp_get`/`ndo_hwtstamp_set` | `≥ 6.6` | 6.6 (core dispatches from 6.6 too) | `linux/netdevice.h`, `net/core/dev_ioctl.c` |
| e1000e: `ethtool_keee` EEE callbacks | `≥ 6.9` | 6.9 | `linux/ethtool.h` |
| genet, r8169: `linux/unaligned.h` | `≥ 6.12` | 6.12 (was `asm/unaligned.h`) | header presence |
| r8169: `mii_bus` C45 callbacks | `≥ 6.3` | 6.3 | `linux/phy.h` |
| r8169: LED hw-control offload | `≥ 6.8` | `TRIGGER_NETDEV_LINK_2500` 6.8 | `linux/leds.h` |

## Stable backports

`LINUX_VERSION_CODE` structurally cannot see a stable backport: 6.1.115 and
6.1.0 share a version code as far as `KERNEL_VERSION(6,1,0)` comparisons are
concerned, but not as far as the headers are concerned. Two consequences:

* **Prefer `#ifndef` for anything macro-shaped.** It is the only check that
  tracks the header rather than the version number. Every macro-shaped shim
  here is guarded that way.
* **Struct and function shims cannot be guarded this way** — `#ifndef` cannot
  see a `struct` tag or an `extern` declaration. Those stay on
  `LINUX_VERSION_CODE` and are a known residual risk if a stable series
  backports one.

Known live case: 6.1.y gained `<net/netdev_queues.h>` between 6.1.112 and
6.1.115. The backport does **not** include `netif_subqueue_completed_wake`
(checked through 6.1.180), but it does mean 6.1.115 is the effective floor for
the 6.1 series, because the shim needs that header to exist at all.

## Buildable range

`<net/netdev_queues.h>` first appears in mainline **6.4**, and r8169 includes it
directly. So the buildable range is not one contiguous interval:

* **6.1.115 – 6.1.y** — the 6.1 stable series carries the header as a backport.
  This is the Debian 12 target. 6.1.0 … 6.1.112 do **not** build.
* **6.2.x, 6.3.x** — not buildable. Mainline has no `netdev_queues.h` and both
  series are EOL, so no backport is coming. Providing a fallback would mean
  reimplementing the BQL wake/stop macros for two dead series; not done
  deliberately.
* **6.4 – 6.19** — buildable (macb and genet from 6.12; see the README).

## Process rule

No version gate lands without the upstream introduction verified — check the
tag before and the tag after, and name the header in the shim comment. A gate
that is merely plausible is a gate that breaks a release nobody builds on.

The CI matrix is deliberately scoped to deployment targets (6.1.180, 6.12.100,
6.18.41), so it does not enforce the whole claimed range. It cannot catch a
wrong gate in 6.13–6.17; source verification is what covers that. If the range
should ever be *enforced* rather than verified, one 6.14 and one 6.16 row would
have caught four of the bugs this audit fixed.
