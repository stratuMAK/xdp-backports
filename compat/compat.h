/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Shared kernel version compatibility layer for out-of-tree network drivers.
 *
 * Every version gate below was checked against the upstream tag that first
 * carries the symbol (mainline tags v6.1..v6.19, plus the 6.1.y stable tree
 * where a backport is relevant).  The introducing version named in each
 * comment is the verified one -- do not change a gate without re-checking.
 *
 * Buildable range: 6.1.115 and up in the 6.1 series, then 6.4 through 6.19.
 * Mainline 6.2 and 6.3 are out: they have no <net/netdev_queues.h> at all
 * (it arrived in 6.4), which both this header and r8169 need.  6.1.y gets it
 * from a stable backport landed between 6.1.112 and 6.1.115, which is why the
 * 6.1 floor is a point release rather than the series.  Both series are EOL,
 * so the gap is deliberate and permanent.
 *
 * See compat/version-gates.md for the per-symbol table and the verification
 * method, and the README for which drivers are supported on which kernels.
 */
#ifndef _OOT_COMPAT_H_
#define _OOT_COMPAT_H_

#include <linux/version.h>

/* ────────────────────────────────────────────────────────────────────────────
 * PM helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* RUNTIME_PM_OPS() has been in <linux/pm.h> since before 6.1 (verified at
 * v6.1), so on every supported kernel this shim is inert -- it is kept only
 * as a safety net for vendor kernels that predate or strip it.  #ifndef
 * rather than a version check because it is a macro.
 */
#ifndef RUNTIME_PM_OPS
#define RUNTIME_PM_OPS(suspend_fn, resume_fn, idle_fn) \
	SET_RUNTIME_PM_OPS(suspend_fn, resume_fn, idle_fn)
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * Timer helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* timer_container_of() was introduced in 6.16 as a replacement for
 * from_timer().  It is a macro so #ifndef is safe.
 */
#ifndef timer_container_of
#define timer_container_of(var, callback_timer, timer_fieldname) \
	from_timer(var, callback_timer, timer_fieldname)
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * NAPI helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* The stubs below take struct napi_struct / struct net_device pointers;
 * pull in their definitions instead of relying on every consumer to
 * include <linux/netdevice.h> before this header. */
#include <linux/netdevice.h>

/* netif_napi_set_irq() was introduced in 6.8 to associate a NAPI instance
 * with a specific IRQ for affinity hinting.  It is a no-op on older kernels.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,8,0)
static inline void netif_napi_set_irq(struct napi_struct *napi, int irq) {}
#endif

/* netdev_sw_irq_coalesce_default_on() was introduced in 6.2.  Reimplement it
 * for older kernels: gro_flush_timeout and napi_defer_hard_irqs have been
 * net_device members since well before 6.1.  Upstream deliberately skips the
 * defaults on PREEMPT_RT, so mirror that.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,2,0)
#include <linux/netdevice.h>
static inline void netdev_sw_irq_coalesce_default_on(struct net_device *dev)
{
	WARN_ON(dev->reg_state == NETREG_REGISTERED);

	if (!IS_ENABLED(CONFIG_PREEMPT_RT)) {
		dev->gro_flush_timeout = 20000;
		dev->napi_defer_hard_irqs = 1;
	}
}
#endif

/* netif_queue_set_napi() and the netdev_queue_type enum were introduced in
 * 6.8 (verified: neither is in netdevice.h, netdev_queues.h or
 * netdev_rx_queue.h at v6.6/v6.7).  Provide empty stubs on older kernels.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,8,0)
enum netdev_queue_type {
	NETDEV_QUEUE_TYPE_RX,
	NETDEV_QUEUE_TYPE_TX,
};
static inline void netif_queue_set_napi(struct net_device *dev,
					unsigned int queue_index,
					enum netdev_queue_type type,
					struct napi_struct *napi) {}
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * Ethtool / hwtstamp helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* struct kernel_ethtool_ts_info was split out from struct ethtool_ts_info in
 * 6.11 (NOT 6.8 -- ethtool.h at v6.8/v6.9/v6.10 has no such struct).  Before
 * that the ethtool_ops .get_ts_info callback takes the plain ethtool_ts_info,
 * so alias the new name to the old one.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,11,0)
#define kernel_ethtool_ts_info ethtool_ts_info
#endif

/* struct kernel_hwtstamp_config was introduced in 6.4, together with
 * <linux/net_tstamp.h> itself (that header does not exist before 6.4; the
 * uapi one, which defines struct hwtstamp_config, does).  Before 6.4 hardware
 * timestamping is configured via struct hwtstamp_config through ndo_eth_ioctl,
 * so alias the new type to the old one.  Only tx_type and rx_filter are
 * accessed, so the layout difference is safe.
 *
 * Gated separately from kernel_ethtool_ts_info above: the two structs landed
 * in different releases and sharing one #if breaks 6.4..6.10 (the macro would
 * rename the kernel's own struct out from under it).
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,4,0)
#include <linux/net_tstamp.h>
#define kernel_hwtstamp_config hwtstamp_config
#endif

/* ethtool_puts() was introduced in 6.8 as a fixed-width string copy helper
 * (an extern declaration in <linux/ethtool.h> as of v6.8; it is not a 6.8.y
 * stable backport).  On older kernels forward to ethtool_sprintf(), which has
 * the same effect and is still present in current kernels.
 *
 * Do NOT define a shim under the kernel's own name: a static definition would
 * collide with the real declaration wherever it exists, including on kernels
 * that backport it.  Drivers call oot_ethtool_puts(), which is safe either way.
 */
#include <linux/ethtool.h>
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,8,0)
static inline void oot_ethtool_puts(u8 **data, const char *str)
{
	ethtool_sprintf(data, "%s", str);
}
#else
#define oot_ethtool_puts(data, str)	ethtool_puts((data), (str))
#endif

/* struct ethtool_keee (EEE with linkmode bitmaps) was introduced in 6.9.
 * On older kernels alias it to the legacy struct ethtool_eee so drivers
 * using the new name compile without changes.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,9,0)
#define ethtool_keee ethtool_eee
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * PTP / timekeeping helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* diff_by_scaled_ppm() and adjust_by_scaled_ppm() were introduced in 6.2.
 * Provide equivalent implementations using mul_u64_u64_div_u64, which has
 * been available since before 6.1.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,2,0)
#include <linux/math64.h>
static inline bool diff_by_scaled_ppm(u64 base, long scaled_ppm, u64 *diff)
{
	bool negative = false;

	if (scaled_ppm < 0) {
		negative = true;
		scaled_ppm = -scaled_ppm;
	}
	*diff = mul_u64_u64_div_u64(base, (u64)scaled_ppm, 1000000ULL << 16);
	return negative;
}

static inline u64 adjust_by_scaled_ppm(u64 base, long scaled_ppm)
{
	u64 diff;

	if (diff_by_scaled_ppm(base, scaled_ppm, &diff))
		return base - diff;
	return base + diff;
}
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * PHY / EEE helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* rgmii_clock() was introduced in 6.14 to map link speed to RGMII clock
 * rates.  Provide an equivalent for older kernels.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,14,0)
#include <linux/phy.h>
static inline long rgmii_clock(int speed)
{
	switch (speed) {
	case SPEED_10:
		return 2500000;
	case SPEED_100:
		return 25000000;
	case SPEED_1000:
		return 125000000;
	default:
		return -EINVAL;
	}
}
#endif

/* phy_disable_eee_mode() was introduced in 6.15 (as a static inline in
 * <linux/phy.h>, so redefining it here on 6.15+ is a hard error, not just a
 * warning).  Upstream does two things: record the mode in
 * eee_disabled_modes so nothing (including `ethtool --set-eee`) can
 * re-enable it, and clear it from the current advertisement.  The
 * fallbacks must cover both halves or the mode comes back the first time
 * userspace touches the EEE configuration:
 *
 * - 6.13..6.14: phy_set_eee_broken() exists (eee_broken_modes became a
 *   linkmode bitmap in 6.13) and is what mainline drivers used before
 *   phy_disable_eee_mode(); broken modes are masked out of every EEE
 *   advertisement and rejected by ethtool.
 *
 * - 6.3..6.12: eee_broken_modes is a u32 of MDIO_EEE_* cap1 bits and
 *   cannot express e.g. 2500baseT, so clear the mode from supported_eee
 *   instead: phy_ethtool_set_eee() validates requested advertisements
 *   against supported_eee, which keeps the mode off for good.  Both
 *   supported_eee and advertising_eee have been linkmode masks in
 *   struct phy_device since 6.3 (gating at 6.9 turned this into a
 *   silent no-op on 6.3..6.8, i.e. EEE stayed advertised).
 *
 * Before 6.3 neither member exists; those kernels manage EEE
 * differently, so a no-op is the only thing available.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,3,0)
static inline void phy_disable_eee_mode(struct phy_device *phydev,
					int link_mode)
{
	/* advertising_eee does not exist before 6.3; nothing to do */
}
#elif LINUX_VERSION_CODE < KERNEL_VERSION(6,13,0)
#include <linux/phy.h>
static inline void phy_disable_eee_mode(struct phy_device *phydev,
					int link_mode)
{
	linkmode_clear_bit(link_mode, phydev->supported_eee);
	linkmode_clear_bit(link_mode, phydev->advertising_eee);
}
#elif LINUX_VERSION_CODE < KERNEL_VERSION(6,15,0)
#include <linux/phy.h>
static inline void phy_disable_eee_mode(struct phy_device *phydev,
					int link_mode)
{
	phy_set_eee_broken(phydev, link_mode);
	linkmode_clear_bit(link_mode, phydev->advertising_eee);
}
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * Phylink helpers (6.14+ API changes)
 * ──────────────────────────────────────────────────────────────────────────── */

/* pcs_get_state() gained an 'unsigned int neg_mode' parameter in 6.14
 * (phylink.h at v6.13 still has the four-argument form).  Use these macros in
 * function signatures and ops tables so the same source compiles on both old
 * and new kernels.
 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,14,0)
#define OOT_PCS_GET_STATE_NEG_MODE_ARG	unsigned int neg_mode,
#else
#define OOT_PCS_GET_STATE_NEG_MODE_ARG
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * Page pool helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* page_pool headers were reorganised in Linux 6.6: the monolithic
 * net/page_pool.h was split into net/page_pool/types.h, core.h and helpers.h.
 * On older kernels include the original combined header.
 *
 * On kernels >= 6.6, net/page_pool/helpers.h transitively pulls in net/xdp.h
 * (and thereby uapi/linux/bpf.h) which defines XDP_PACKET_HEADROOM.  The old
 * net/page_pool.h does not, so provide the fallback define here.
 *
 * Note: page_pool_dma_sync_for_cpu() (6.10) and page_pool_params.netdev (6.8)
 * were added later; those are guarded separately below.
 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,6,0)
#include <net/page_pool/helpers.h>
#else
#include <net/page_pool.h>
#ifndef XDP_PACKET_HEADROOM
#define XDP_PACKET_HEADROOM 256
#endif
#endif

/* page_pool_dma_sync_for_cpu() was introduced in Linux 6.10 (page_pool/
 * helpers.h at v6.7/v6.8/v6.9 does not have it).  Provide an equivalent
 * implementation on older kernels using dma_sync_single_range_for_cpu().
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,10,0)
#include <linux/dma-mapping.h>
static inline void page_pool_dma_sync_for_cpu(const struct page_pool *pool,
					      const struct page *page,
					      u32 offset, u32 dma_sync_size)
{
	/* Match the >= 6.10 in-kernel helper, which adds pool->p.offset to
	 * the caller-supplied offset. */
	dma_sync_single_range_for_cpu(pool->p.dev,
				      page_pool_get_dma_addr((struct page *)page),
				      offset + pool->p.offset, dma_sync_size,
				      pool->p.dma_dir);
}
#endif

/* dev->xdp_features / NETDEV_XDP_ACT_* were introduced in Linux 6.3
 * (66c0e13ad236).  Native program attach does not depend on them
 * (ndo_bpf is enough), but since 6.3 devmap refuses XDP_REDIRECT *into*
 * a device that does not advertise NETDEV_XDP_ACT_NDO_XMIT, AF_XDP
 * zero-copy binding requires NETDEV_XDP_ACT_XSK_ZEROCOPY, and the flags
 * are what bpftool/netlink report as the device's XDP capabilities.
 * No-op on older kernels.
 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,3,0)
#define OOT_SET_XDP_FEATURES(dev, feats) ((dev)->xdp_features = (feats))
#else
#define OOT_SET_XDP_FEATURES(dev, feats) do { } while (0)
#endif

/* struct page_pool_params.napi appeared in Linux 6.4 (in the pre-split
 * net/page_pool.h; v6.3 does not have it) and .netdev in Linux 6.8 (the
 * page_pool_params_slow group; v6.6 and v6.7 have neither).  They are gated
 * separately because they landed four releases apart -- gating both at 6.7
 * dropped the NAPI association on 6.4..6.6 and broke the build on 6.7, where
 * .netdev does not exist yet.
 *
 * There is no 'queue_idx' member in any of these releases; the earlier
 * comment naming one was wrong and nothing here ever set it.
 *
 * Setting .napi as far back as 6.4 is safe, not just legal: page_pool_destroy()
 * has called page_pool_unlink_napi() internally since 6.4, so the pool/NAPI
 * lifetime is handled by the core on every kernel where the member exists, and
 * all four drivers here tear down with a plain page_pool_destroy().
 *
 * OOT_PAGE_POOL_NAPI_INIT expands to a designated-initializer fragment
 * (including the trailing comma) so it can be used inside a compound literal.
 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,4,0)
#define OOT_PAGE_POOL_NAPI_INIT(napi_ptr)	.napi = (napi_ptr),
#else
#define OOT_PAGE_POOL_NAPI_INIT(napi_ptr)
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,8,0)
#define OOT_PAGE_POOL_SET_NETDEV(params, dev)	\
	do { (params)->netdev = (dev); } while (0)
#else
#define OOT_PAGE_POOL_SET_NETDEV(params, dev)	do { } while (0)
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * platform_driver.remove return type
 * ──────────────────────────────────────────────────────────────────────────── */

/* platform_driver.remove changed its return type from int to void in 6.11.
 * On 6.3–6.10 the void-returning callback belongs in .remove_new; the old
 * .remove field still expects int.  On < 6.3 only .remove (int) exists so
 * we generate a tiny wrapper.
 *
 * Usage in a driver:
 *   OOT_PLATFORM_REMOVE_DECL(my_remove_fn);   // right after the void defn
 *   static struct platform_driver my_drv = {
 *       OOT_PLATFORM_REMOVE(my_remove_fn),    // expands to .remove[_new] = …
 *   };
 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,11,0)
#define OOT_PLATFORM_REMOVE_DECL(fn)
#define OOT_PLATFORM_REMOVE(fn)        .remove = (fn)
#elif LINUX_VERSION_CODE >= KERNEL_VERSION(6,3,0)
#define OOT_PLATFORM_REMOVE_DECL(fn)
#define OOT_PLATFORM_REMOVE(fn)        .remove_new = (fn)
#else
#define OOT_PLATFORM_REMOVE_DECL(fn) \
	static int fn##__remove_compat(struct platform_device *pdev) \
	{ fn(pdev); return 0; }
#define OOT_PLATFORM_REMOVE(fn)        .remove = fn##__remove_compat
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * Workqueue helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* disable_work(), disable_work_sync() and enable_work() were introduced in
 * 6.10.  They add a disable counter on top of cancel_work[_sync](): while a
 * work item is disabled, queueing it is rejected outright.
 *
 * On older kernels map them onto the cancel_work[_sync]() pattern the same
 * drivers used before the conversion.  The counter itself cannot be
 * emulated, so a work item "disabled" this way can still be re-queued;
 * callers that rely on that must keep their own guard (r8169, the only user
 * here, gates rtl_task() on its own flag bitmap and on netif_running()).
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,10,0)
#include <linux/workqueue.h>
static inline bool disable_work(struct work_struct *work)
{
	return cancel_work(work);
}
static inline bool disable_work_sync(struct work_struct *work)
{
	return cancel_work_sync(work);
}
static inline bool enable_work(struct work_struct *work)
{
	return false;
}
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * netdev queue helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* netif_subqueue_completed_wake() was introduced in 6.4, not 6.6.  Express it
 * with the pieces netdev_queues.h already provides: account the completed
 * packets, then wake the queue if enough descriptors are free again.
 *
 * The #ifndef is the load-bearing part, and the version check only avoids
 * pulling in the definition where it cannot be needed.  LINUX_VERSION_CODE
 * structurally cannot see stable backports, and this header is exactly the
 * kind that gets one: 6.1.y grew <net/netdev_queues.h> itself somewhere
 * between 6.1.112 and 6.1.115.  (That backport does *not* include this macro
 * -- checked through 6.1.180 -- but the next one might.)
 *
 * Consequence for 6.1: kernels older than 6.1.115 have no netdev_queues.h at
 * all and cannot build this, which is why 6.1.115 is the documented floor.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,4,0)
#include <net/netdev_queues.h>
#ifndef netif_subqueue_completed_wake
#define netif_subqueue_completed_wake(dev, idx, pkts, bytes, get_desc, start_thrs) \
	do {								\
		struct netdev_queue *_txq;				\
									\
		if ((pkts) && (bytes)) {				\
			_txq = netdev_get_tx_queue((dev), (idx));	\
			netdev_tx_completed_queue(_txq, (pkts), (bytes)); \
			netif_txq_maybe_wake(_txq, (get_desc), (start_thrs)); \
		}							\
	} while (0)
#endif
#endif

/* net_device.pcpu_stat_type (and the NETDEV_PCPU_STAT_* enum) was introduced
 * in 6.7.  Setting it to NETDEV_PCPU_STAT_TSTATS makes register_netdev()
 * allocate dev->tstats and unregister free them.  Before 6.7 the driver owns
 * that allocation; upstream r8169 did it with devm_netdev_alloc_pcpu_stats(),
 * which has been available since well before 6.1, so mirror that.
 *
 * Evaluates to 0 on success and -ENOMEM if the pre-6.7 allocation fails.
 * Must be called before register_netdev(), like the assignment it replaces.
 *
 * The member reached 6.1.y and 6.6.y through stable backports, so on those
 * kernels this takes the fallback path even though the core would have
 * handled it.  That is safe -- the driver-owned allocation is exactly what
 * the core would have made, and the core does not touch dev->tstats unless
 * pcpu_stat_type is set -- but it does mean the two paths are not selected
 * strictly by capability.  A struct member cannot be probed with #ifndef.
 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,7,0)
#define OOT_SET_PCPU_TSTATS(dev, parent)				\
	({ (dev)->pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS; 0; })
#else
#define OOT_SET_PCPU_TSTATS(dev, parent)				\
	({								\
		(dev)->tstats = devm_netdev_alloc_pcpu_stats(		\
					(parent), struct pcpu_sw_netstats); \
		(dev)->tstats ? 0 : -ENOMEM;				\
	})
#endif

/* net_device.wol_enabled moved into the separately allocated
 * net_device.ethtool state struct (struct ethtool_netdev_state) in 6.11.
 * v6.10 still has the plain net_device.wol_enabled member; neither
 * dev->ethtool nor struct ethtool_netdev_state exists before 6.11.  Drivers
 * use this accessor so the field is reachable on both layouts.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,11,0)
#define oot_netdev_wol_enabled(dev)	((dev)->wol_enabled)
#else
#define oot_netdev_wol_enabled(dev)	((dev)->ethtool->wol_enabled)
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * PCI helpers
 * ──────────────────────────────────────────────────────────────────────────── */

/* PCI_IRQ_INTX was named PCI_IRQ_LEGACY before 6.8 (verified: v6.7 has only
 * PCI_IRQ_LEGACY, v6.8 has PCI_IRQ_INTX).  It is a macro, so
 * #ifndef also covers kernels that backported the new spelling -- but only
 * if linux/pci.h has already been read, otherwise this defines the fallback
 * and the kernel header then redefines it.
 */
#include <linux/pci.h>
#ifndef PCI_IRQ_INTX
#define PCI_IRQ_INTX	PCI_IRQ_LEGACY
#endif

/* pcim_iomap_region() was introduced in 6.12 as a single-BAR replacement for
 * pcim_iomap_regions() + pcim_iomap_table() (pci.h at v6.11 has neither the
 * function nor a declaration).  Build it from those on older kernels; both
 * return the same managed mapping.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,12,0)
#include <linux/pci.h>
static inline void __iomem *pcim_iomap_region(struct pci_dev *pdev, int bar,
					      const char *name)
{
	int rc = pcim_iomap_regions(pdev, BIT(bar), name);

	if (rc)
		return IOMEM_ERR_PTR(rc);

	return pcim_iomap_table(pdev)[bar];
}
#endif

/* ────────────────────────────────────────────────────────────────────────────
 * PHY helpers (continued)
 * ──────────────────────────────────────────────────────────────────────────── */

/* phy_support_eee() was introduced in 6.9, when phylib stopped advertising
 * EEE unless the MAC opts in.  Before that phylib advertised EEE by default,
 * so the correct fallback is to do nothing.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,9,0)
#include <linux/phy.h>
static inline void phy_support_eee(struct phy_device *phydev) {}
#endif

#endif /* _OOT_COMPAT_H_ */
