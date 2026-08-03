/* SPDX-License-Identifier: GPL-2.0 */
/* Copyright(c) 1999 - 2024 Intel Corporation.
 *
 * e1000e-specific kernel version compatibility layer.
 * Generic shims live in ../compat/compat.h; this file adds only
 * definitions that are unique to the e1000e driver.
 */
#ifndef _E1000E_COMPAT_H_
#define _E1000E_COMPAT_H_

#include "../compat/compat.h"

/* Filling a struct system_counterval_t by hand only became possible in 6.11.
 *
 * Two changes are involved and they are three releases apart:
 *   6.9  struct system_counterval_t swapped 'struct clocksource *cs' for
 *        'enum clocksource_ids cs_id'.
 *   6.11 CSID_X86_ART was added to enum clocksource_ids, and
 *        convert_art_to_tsc() was removed from <asm/tsc.h> in the same
 *        release.
 *
 * So on everything up to and including 6.10 the only way to get a correctly
 * filled structure is convert_art_to_tsc(); assigning cs_id = CSID_X86_ART
 * does not compile there because the enumerator does not exist yet.  Gating
 * this at 6.9 (the struct change) rather than 6.11 (the enumerator) broke
 * 6.9 and 6.10.
 *
 * x86 only, like upstream: the users are inside CONFIG_E1000E_HWTS, which
 * depends on X86 in the kernel's own Kconfig.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,11,0)
#define E1000E_SYSVAL_VIA_CONVERT_ART 1
#endif

/* struct cyclecounter's .read callback dropped its 'const' qualifier in 6.17,
 * not 6.13: <linux/timecounter.h> declares
 * u64 (*read)(const struct cyclecounter *cc) all the way through v6.16 and
 * u64 (*read)(struct cyclecounter *cc) from v6.17.  Use this macro in the
 * function signature so it always matches what the kernel expects.
 */
#if LINUX_VERSION_CODE < KERNEL_VERSION(6,17,0)
#define E1000E_CC_READ_CONST const
#else
#define E1000E_CC_READ_CONST
#endif

/* Map the old driver-specific page_pool macro names to the shared ones. */
#define E1000E_PAGE_POOL_NAPI_INIT(napi_ptr)	OOT_PAGE_POOL_NAPI_INIT(napi_ptr)
#define E1000E_PAGE_POOL_SET_NETDEV(params, dev) OOT_PAGE_POOL_SET_NETDEV(params, dev)

#endif /* _E1000E_COMPAT_H_ */
