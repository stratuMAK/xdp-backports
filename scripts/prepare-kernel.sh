#!/bin/bash
#
# Download a mainline kernel release and prepare it as a build target for
# out-of-tree modules (the equivalent of a distro linux-headers package).
#
# Usage: scripts/prepare-kernel.sh <version> <arch> <destdir> [tarball-cache]
#
#   version  any kernel.org release, e.g. 6.7, 6.12.100, 6.1.180. Prefer the
#            point release you actually deploy: stable backports move APIs
#            into a series after its .0, so the .0 release is not the compat
#            target the matrix cares about (e1000e builds on 6.1.180 but not
#            on 6.1.0)
#   arch     x86_64 | arm64
#   destdir  where the extracted tree ends up (destdir/linux-<version>)
#
# Prints the prepared KDIR on stdout.
#
set -euo pipefail

[ $# -ge 3 ] || { echo "usage: $0 <version> <arch> <destdir> [tarball-cache]" >&2; exit 2; }

VERSION="$1"
ARCH_IN="$2"
DEST="$3"
CACHE="${4:-$DEST/.tarballs}"

case "$ARCH_IN" in
	x86_64) KARCH=x86_64; CROSS= ;;
	arm64)  KARCH=arm64;  CROSS=aarch64-linux-gnu- ;;
	*) echo "error: unsupported arch '$ARCH_IN' (want x86_64 or arm64)" >&2; exit 1 ;;
esac

missing=()
for tool in curl tar make gcc bc bison flex rsync; do
	command -v "$tool" > /dev/null || missing+=("$tool")
done
if [ -n "$CROSS" ] && ! command -v "${CROSS}gcc" > /dev/null; then
	missing+=("${CROSS}gcc")
fi
if [ ${#missing[@]} -ne 0 ]; then
	echo "error: missing build tools: ${missing[*]}" >&2
	echo "  Debian/Ubuntu: sudo apt install bc bison flex libelf-dev libssl-dev rsync" >&2
	echo "  arm64 cross:   sudo apt install gcc-aarch64-linux-gnu" >&2
	exit 1
fi

TARBALL="$CACHE/linux-$VERSION.tar.xz"
URL="https://cdn.kernel.org/pub/linux/kernel/v${VERSION%%.*}.x/linux-$VERSION.tar.xz"
KDIR="$DEST/linux-$VERSION"

mkdir -p "$CACHE" "$DEST"

if [ ! -s "$TARBALL" ]; then
	echo "==> fetching $URL" >&2
	curl -fsSL --retry 3 --retry-delay 5 -o "$TARBALL.part" "$URL"
	mv "$TARBALL.part" "$TARBALL"
else
	echo "==> using cached $TARBALL" >&2
fi

if [ ! -d "$KDIR" ]; then
	echo "==> extracting linux-$VERSION" >&2
	# Extract into a temp dir and rename into place so an interrupted
	# extraction never leaves a partial $KDIR that looks complete.
	TMPDIR_EXTRACT="$(mktemp -d "$DEST/.linux-$VERSION.tmp.XXXXXX")"
	trap 'rm -rf "$TMPDIR_EXTRACT"' EXIT
	tar -xf "$TARBALL" -C "$TMPDIR_EXTRACT"
	mv "$TMPDIR_EXTRACT/linux-$VERSION" "$KDIR"
	rm -rf "$TMPDIR_EXTRACT"
	trap - EXIT
fi

# Options the drivers need declared in the headers they include. A plain
# x86_64 defconfig leaves OF/phylib off, which would make the SoC drivers
# (macb, genet) untestable there; enabling them explicitly keeps the build
# matrix uniform across architectures instead of carving out exceptions.
CONFIGS=(
	MODULES
	OF
	OF_MDIO
	PHYLIB
	FIXED_PHY
	PHYLINK
	PTP_1588_CLOCK
	BPF_SYSCALL
	XDP_SOCKETS
	PCI
)

echo "==> configuring $KDIR for $ARCH_IN" >&2
make -C "$KDIR" ARCH="$KARCH" CROSS_COMPILE="$CROSS" defconfig >&2

for opt in "${CONFIGS[@]}"; do
	"$KDIR/scripts/config" --file "$KDIR/.config" --enable "$opt"
done
make -C "$KDIR" ARCH="$KARCH" CROSS_COMPILE="$CROSS" olddefconfig >&2

# olddefconfig silently drops options whose dependencies are unmet on this
# arch. Report those rather than letting a build failure look mysterious.
off=()
for opt in "${CONFIGS[@]}"; do
	grep -q "^CONFIG_$opt=[ym]" "$KDIR/.config" || off+=("$opt")
done
if [ ${#off[@]} -ne 0 ]; then
	echo "==> note: not enabled on $ARCH_IN: ${off[*]}" >&2
fi

echo "==> preparing modules for $KDIR" >&2
make -C "$KDIR" -j"$(nproc)" ARCH="$KARCH" CROSS_COMPILE="$CROSS" \
	modules_prepare >&2

echo "$KDIR"
