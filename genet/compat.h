/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * genet-specific kernel version compatibility layer for out-of-tree builds.
 * Generic shims live in ../compat/compat.h; this file adds only
 * definitions that are unique to the genet driver.
 */
#ifndef _GENET_COMPAT_H_
#define _GENET_COMPAT_H_

#include "../compat/compat.h"

/* ────────────────────────────────────────────────────────────────────────────
 * PHY / EEE helpers (pre-6.9)
 * ──────────────────────────────────────────────────────────────────────────── */

/* phy_support_eee() now lives in ../compat/compat.h -- r8169 needs it too. */

/* phydev->enable_tx_lpi was introduced in 6.9 (EEE rework).  On older
 * kernels use eee_enabled, which served the same purpose -- but that
 * field itself only exists from 6.3 (phylib EEE state rework), so the
 * fallback cannot claim anything below that.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,3,0)
#error "genet compat requires kernel >= 6.3 (no phydev EEE state before that)"
#elif LINUX_VERSION_CODE < KERNEL_VERSION(6,9,0)
#define oot_phydev_tx_lpi(phydev)  ((phydev)->eee_enabled)
#else
#define oot_phydev_tx_lpi(phydev)  ((phydev)->enable_tx_lpi)
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * unimac_mdio_pdata helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* The 'clk' field was added to struct unimac_mdio_pdata in 6.9.
 * On older kernels the clock is managed internally; skip the assignment.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,9,0)
#define OOT_UNIMAC_MDIO_SET_CLK(ppd, clk_ptr)  do { } while (0)
#else
#define OOT_UNIMAC_MDIO_SET_CLK(ppd, clk_ptr)  ((ppd).clk = (clk_ptr))
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * DIM (Dynamic Interrupt Moderation) helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* net_dim() changed signature in 6.13: the end_sample parameter became a
 * pointer (const struct dim_sample *) instead of being passed by value.
 * (dim.h at v6.12 still takes it by value; v6.13 takes the pointer.)
 * Wrap the call so the new calling convention compiles on older kernels.
 */
#include <linux/dim.h>

#if LINUX_VERSION_CODE < KERNEL_VERSION(6,13,0)
#define oot_net_dim(dim_ptr, sample_ptr)  net_dim((dim_ptr), *(sample_ptr))
#else
#define oot_net_dim(dim_ptr, sample_ptr)  net_dim((dim_ptr), (sample_ptr))
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * Legacy platform_data probe path
 * ──────────────────────────────────────────────────────────────────────────── */

/* <linux/platform_data/bcmgenet.h> was removed upstream in 6.19, once the
 * last in-tree board files using the non-DT probe path were gone.  This
 * driver still supports that path, so define the struct ourselves when the
 * kernel no longer provides it.
 *
 * Detected with __has_include() rather than a version check: it is the
 * header's presence that decides, and that survives both stable backports
 * and vendor trees that keep the header longer than mainline did.  The
 * definition mirrors the last upstream one (v6.18) field for field.
 *
 * On 6.19+ nothing can populate dev.platform_data with this any more, so the
 * probe path is dead there -- it just still has to compile.
 */
#if defined(__has_include)
#  if __has_include(<linux/platform_data/bcmgenet.h>)
#    define OOT_HAVE_BCMGENET_PLATFORM_DATA_H 1
#  endif
#else
#  define OOT_HAVE_BCMGENET_PLATFORM_DATA_H 1
#endif

#ifdef OOT_HAVE_BCMGENET_PLATFORM_DATA_H
#include <linux/platform_data/bcmgenet.h>
#else
#include <linux/types.h>
#include <linux/if_ether.h>
#include <linux/phy.h>
struct bcmgenet_platform_data {
	bool		mdio_enabled;
	phy_interface_t	phy_interface;
	int		phy_address;
	int		phy_speed;
	int		phy_duplex;
	u8		mac_address[ETH_ALEN];
	int		genet_version;
};
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * Fixed PHY helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* fixed_phy_register() lost its irq parameter in 6.16, where it also became
 * fixed_phy_register(const struct fixed_phy_status *, struct device_node *).
 * v6.15 still has the three-argument form taking a non-const status, hence
 * the cast on the pre-6.16 path.  On older kernels pass PHY_POLL as irq to
 * match the new behaviour.
 */
#include <linux/phy_fixed.h>

#if LINUX_VERSION_CODE < KERNEL_VERSION(6,16,0)
#define oot_fixed_phy_register(status, np) \
	fixed_phy_register(PHY_POLL, (struct fixed_phy_status *)(status), (np))
#else
#define oot_fixed_phy_register(status, np) \
	fixed_phy_register((status), (np))
#endif

#endif /* _GENET_COMPAT_H_ */
