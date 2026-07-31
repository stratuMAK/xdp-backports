# Compat version-gate audit — verified corrections

Status: **pending** — apply after fix-genet-sync is tested and merged (it
touches the same page_pool section of compat/compat.h).

Every shimmed API below was checked against upstream tags (elixir.bootlin.com /
raw tag checkouts, 2026-07-31). The current gates only had to be right on the
CI matrix kernels (6.1.y, 6.12.y, 6.18.y); all errors sit in the ranges the
matrix does not build. None of this breaks the supported deployment targets
(Debian 12 x86_64, Debian 13, Raspberry Pi) — it breaks the claim that the
compat layer covers 6.1 through 6.18+.

## Wrong gates in compat/compat.h

| Shim | Gate is | Must be | First upstream version | Broken range today | Affected drivers |
|---|---|---|---|---|---|
| `netif_napi_set_irq` | `< 6.5` | `< 6.8` | v6.8 | 6.5–6.7 | e1000e |
| `netif_queue_set_napi` | `< 6.6` | `< 6.8` | v6.8 | 6.6–6.7 | e1000e |
| `netdev_sw_irq_coalesce_default_on` | `< 6.5` | `< 6.2` | v6.2 | 6.2–6.4 (redefinition of the kernel's static inline) | macb, genet, r8169 |
| `kernel_ethtool_ts_info` alias | `< 6.8` | `< 6.11` | v6.11 | 6.8–6.10 | macb, e1000e |
| `kernel_hwtstamp_config` alias | `< 6.8` | `< 6.4` | v6.4 | 6.4–6.7 (macro renames the real struct) | macb, e1000e |
| `page_pool_dma_sync_for_cpu` | `< 6.7` | `< 6.10` | v6.10 | 6.7–6.9 | all four |
| `OOT_PAGE_POOL_SET_NETDEV` | `>= 6.7` | `>= 6.8` | `netdev` member: v6.8 | 6.7 | genet, r8169, e1000e |
| `oot_netdev_wol_enabled` switch | `6.10` | `6.11` | `dev->ethtool` (struct ethtool_netdev_state): v6.11; direct `wol_enabled` member still present in v6.10 | 6.10 | r8169 |
| `pcim_iomap_region` | `< 6.11` | `< 6.12` | v6.12 | 6.11 | r8169 |
| `phy_disable_eee_mode` middle branch | `< 6.18` | `< 6.15` | v6.15 | 6.15–6.17 (static inline clashes with the real declaration) | r8169 |
| `rgmii_clock` | `< 6.13` | `< 6.14` | v6.14 | 6.13 | macb |
| `OOT_PCS_GET_STATE_NEG_MODE_ARG` | `>= 6.13` | `>= 6.14` | neg_mode param: v6.14 | 6.13 (pcs_get_state signature mismatch) | macb |
| `netif_subqueue_completed_wake` | `< 6.6` | `< 6.4` + `#ifndef` guard | v6.4 mainline; **backported into 6.1 stable between 6.1.100 and 6.1.115** | 6.4–6.5 macro redefinition; redefinition *warning* on current 6.1.y (visible in CI warning summary) | r8169 |

## Wrong gates in genet/compat.h

| Shim | Gate is | Must be | Change happened in | Broken range today |
|---|---|---|---|---|
| `oot_net_dim` | `< 6.18` | `< 6.13` | net_dim() 2nd param became `const struct dim_sample *` in v6.13 | 6.13–6.17 |
| `oot_fixed_phy_register` | `< 6.18` | `< 6.16` | fixed_phy_register() dropped the `irq` param in v6.16 | 6.16–6.17 |

## Structural changes needed alongside the value fixes

* **Split the `kernel_hwtstamp_config` / `kernel_ethtool_ts_info` block.**
  They share one `#if < 6.8` today but their true versions differ (6.4 vs
  6.11).
* **`#ifndef`-guard every macro-shaped shim** (the RUNTIME_PM_OPS /
  kzalloc_objs pattern). It is the only defense against stable backports,
  which `LINUX_VERSION_CODE` checks structurally cannot see —
  `netif_subqueue_completed_wake` on 6.1.y is the live example.
* **Take the page_pool section from fix-genet-sync, not from main.** That
  branch fixes `page_pool_dma_sync_for_cpu()` to add `pool->p.offset`
  (a real runtime bug in the fallback, wrong sync range on pre-gate kernels)
  and adds `OOT_SET_XDP_FEATURES`. Expect merge conflicts in compat/compat.h,
  genet/bcmgenet.c (ethtool_puts -> oot_ethtool_puts rename), and
  r8169/r8169_main.c.

## Doc-only corrections (no build impact)

* `timer_container_of` comment says 6.12; actually v6.16 (`#ifndef`-guarded,
  so harmless).
* compat/compat.h line 4 claims "Supports Linux 6.1 through 6.18+" — until the
  gates above are fixed, the honest claim is the deployment targets only:
  Debian 12 (6.1.y new enough to carry the netdev_queues.h backport,
  ~6.1.115+), Debian 13 / RPi (6.12.y), RPi (6.18.y). Do not tag a release
  with the 6.1–6.18+ wording before either fixing the gates or narrowing the
  claim (README repeats it).
* scripts/prepare-kernel.sh header still says the ".0 release is the
  strictest compat target"; the matrix deliberately uses point releases.

## Verified-correct gates (checked, no action)

`RUNTIME_PM_OPS`, `kzalloc_objs`, `oot_ethtool_puts`, `ethtool_keee` (v6.9),
`diff_by_scaled_ppm`/`adjust_by_scaled_ppm` (v6.2), page_pool header split
(v6.6), `OOT_PAGE_POOL_NAPI_INIT` at 6.7 (member exists since v6.4; gate is
merely conservative), platform remove `.remove_new` (v6.3) / void `.remove`
(v6.11), `disable_work`/`enable_work` (v6.10), `PCI_IRQ_INTX` (guarded),
`phy_support_eee` (v6.9), `phy_device.advertising_eee` exists in v6.9 (lower
bound of the phy_disable_eee_mode ladder is right), e1000e EEE gate at 6.9
(fixed in ea46530).

Not verified (plausible, low risk, check when touched): e1000e
`E1000E_SYSVAL_USES_CS_PTR` (6.9), `E1000E_CC_READ_CONST` (6.13), genet
`oot_phydev_tx_lpi` (6.9), `OOT_UNIMAC_MDIO_SET_CLK` (6.9).

## Process rule going forward

No version gate lands without the upstream introduction verified (elixir or
the introducing commit named in the shim comment). Prefer feature detection
(`#ifndef`) over `LINUX_VERSION_CODE` wherever the symbol is a macro. If the
full 6.1–6.18 range should ever be *enforced* rather than claimed, one
6.15/6.16 matrix row would have caught five of the bugs above, and a 6.6.x
genet row covers the RT target.
