#!/bin/bash
#
# Sanity-check built DKMS .deb packages.
#
# The version is embedded both in the /usr/src/<pkg>-<version>/ install paths
# and in dkms.conf's PACKAGE_VERSION. If those ever disagree, DKMS silently
# fails to find the source tree on the target machine, so verify they match
# and that every file DKMS needs actually shipped.
#
# Usage: scripts/check-deb.sh <dir with .deb files>
#
set -euo pipefail

DRIVERS=(macb e1000e genet r8169)

DEBDIR="${1:-.}"
REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
rc=0

fail() { echo "  FAIL: $*" >&2; rc=1; }

for d in "${DRIVERS[@]}"; do
	pkg="$d-xdp-dkms"

	# The version the current tree would build, from the same source of truth
	# debian/rules uses. Matching the exact filename keeps a stale .deb from
	# a previous version (alphabetically first in a dirty tree) from being
	# validated in place of the fresh build.
	expected="$(cd "$REPO_ROOT/$d" && dpkg-parsechangelog -SVersion)"

	candidates=()
	for candidate in "$DEBDIR/${pkg}_${expected}_"*.deb; do
		[ -f "$candidate" ] && candidates+=("$candidate")
	done

	if [ ${#candidates[@]} -eq 0 ]; then
		echo "$pkg: no ${pkg}_${expected}_*.deb in $DEBDIR (stale tree? re-run 'make deb')" >&2
		rc=1
		continue
	elif [ ${#candidates[@]} -gt 1 ]; then
		echo "$pkg: ambiguous — multiple ${pkg}_${expected}_*.deb in $DEBDIR:" >&2
		printf '  %s\n' "${candidates[@]}" >&2
		rc=1
		continue
	fi
	deb="${candidates[0]}"

	echo "$pkg: $(basename "$deb")"

	version="$(dpkg-deb -f "$deb" Version)"
	src="/usr/src/$d-xdp-$version"

	tmp="$(mktemp -d)"
	dpkg-deb -x "$deb" "$tmp"

	conf="$tmp$src/dkms.conf"
	if [ ! -f "$conf" ]; then
		fail "missing $src/dkms.conf — do the debian/*.install paths match the version?"
		rm -rf "$tmp"
		continue
	fi

	conf_version="$(sed -n 's/^PACKAGE_VERSION="\(.*\)"/\1/p' "$conf")"
	if [ "$conf_version" != "$version" ]; then
		fail "dkms.conf PACKAGE_VERSION ($conf_version) != package version ($version)"
	fi

	if grep -q '@VERSION@' "$conf"; then
		fail "dkms.conf still contains the @VERSION@ placeholder"
	fi

	# Everything the out-of-tree build needs must be present.
	for f in "$src/$d/Kbuild" "$src/$d/Makefile" "$src/compat/compat.h" \
	         "/etc/modprobe.d/$d-xdp.conf"; do
		[ -e "$tmp$f" ] || fail "missing $f"
	done

	compgen -G "$tmp$src/$d/*.c" > /dev/null || fail "no .c sources under $src/$d/"

	# The initramfs carries its own copy of /etc/modprobe.d, so without this
	# trigger the blacklist does not reach early boot and the in-tree driver
	# still claims the device there. Silent breakage, hence checked here.
	ctrl="$(mktemp -d)"
	dpkg-deb -e "$deb" "$ctrl"
	grep -qx 'activate-noawait update-initramfs' "$ctrl/triggers" 2>/dev/null \
		|| fail "missing 'activate-noawait update-initramfs' trigger"
	rm -rf "$ctrl"

	# Templates and Kbuild leftovers must not leak into the package.
	if compgen -G "$tmp$src/$d/*.in" > /dev/null; then
		fail "*.in template shipped in package"
	fi
	if compgen -G "$tmp$src/$d/*.mod.c" > /dev/null; then
		fail "Kbuild *.mod.c leftover shipped in package"
	fi

	rm -rf "$tmp"
done

if [ "$rc" -eq 0 ]; then
	echo "all packages OK"
fi
exit "$rc"
