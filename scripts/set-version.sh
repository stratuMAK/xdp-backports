#!/bin/bash
#
# Stamp a package version into every driver's debian/changelog.
#
# debian/changelog is the single source of truth for the version: debian/rules
# reads it with dpkg-parsechangelog and generates dkms.conf and the dh_install
# file list (which embed the version in their /usr/src paths) from the .in
# templates. So setting the changelog version here is enough.
#
# Usage:
#   scripts/set-version.sh [--from-git [<since>]] <version> [entry text]
#
# Examples:
#   scripts/set-version.sh 6.18.36+xdp2 "Fix genet RX refill."
#   scripts/set-version.sh --from-git 6.18.36+xdp2
#   scripts/set-version.sh --from-git v6.18.35+xdp1 6.18.36+xdp2
#
# With --from-git the entry bullets are the commit subjects since <since>
# (default: the previous tag), filtered per driver to the paths that end up in
# that driver's package -- so genet's changelog does not list macb fixes. The
# release workflow uses this, which keeps git the source of truth while the
# committed changelog stays valid for a plain `make deb` in a fresh clone.
#
# Re-stamping the version that is already on top replaces that entry rather
# than piling up duplicates.
#
set -euo pipefail

DRIVERS=(macb e1000e genet r8169)

# What a package version must look like: a dotted numeric core (e.g. 6.18.35)
# optionally followed by a +/~ suffix (e.g. +xdp1, ~rc2). Native source
# packages (debian/source/format is "3.0 (native)") must not carry a Debian
# revision, so '-' stays invalid. The dotted-core requirement is what keeps a
# bare commit SHA like 80af247 from being mistaken for a version.
VERSION_RE='^[0-9]+\.[0-9]+(\.[0-9]+)*([+~][A-Za-z0-9.+~]*)?$'

usage() {
	echo "usage: $0 [--from-git [<since>]] <version> [entry text]" >&2
	exit 2
}

FROM_GIT=0
SINCE=""

while [ $# -gt 0 ]; do
	case "$1" in
		--from-git)
			FROM_GIT=1
			shift
			# An optional <since> ref may follow. Anything that does not
			# look like a version (see VERSION_RE) is taken as the ref, so
			# tags (v6.18.35+xdp1), branches (origin/xdp) and bare SHAs
			# (80af247) all work without being mistaken for the version.
			if [ $# -gt 1 ] && ! [[ "$1" =~ $VERSION_RE ]]; then
				SINCE="$1"
				shift
			fi
			;;
		-h|--help) usage ;;
		--*) echo "error: unknown option '$1'" >&2; usage ;;
		*) break ;;
	esac
done

[ $# -ge 1 ] || usage
VERSION="$1"
MESSAGE="${2:-Release $VERSION.}"

if ! [[ "$VERSION" =~ $VERSION_RE ]]; then
	echo "error: '$VERSION' is not a valid package version" >&2
	echo "       expected: dotted numerics plus optional +/~ suffix, e.g. 6.18.35+xdp1" >&2
	exit 1
fi

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DATE="$(date -R)"

if [ -n "${DEBFULLNAME:-}" ] && [ -n "${DEBEMAIL:-}" ]; then
	MAINTAINER="$DEBFULLNAME <$DEBEMAIL>"
else
	MAINTAINER=""
fi

if [ "$FROM_GIT" -eq 1 ]; then
	git -C "$REPO_ROOT" rev-parse --git-dir > /dev/null 2>&1 || {
		echo "error: --from-git requires a git checkout" >&2
		exit 1
	}
	if [ -z "$SINCE" ]; then
		# The previous tag, if there is one. At release time HEAD is the
		# tag being released, hence HEAD^.
		SINCE="$(git -C "$REPO_ROOT" describe --tags --abbrev=0 HEAD^ 2>/dev/null || true)"
	fi
	if [ -n "$SINCE" ]; then
		echo "collecting commits since $SINCE"
		RANGE="$SINCE..HEAD"
	else
		echo "no previous tag found; using full history"
		RANGE="HEAD"
	fi
fi

# Emit changelog bullets for one driver, wrapped the way dpkg expects.
bullets() {
	local driver="$1"

	if [ "$FROM_GIT" -eq 0 ]; then
		printf '%s\n' "$MESSAGE"
		return
	fi

	# Only the paths that end up in this driver's package: its own directory
	# (sources, Kbuild, debian/) plus the shared compat header it ships.
	local subjects
	subjects="$(git -C "$REPO_ROOT" log --no-merges --pretty=%s "$RANGE" \
		-- "$driver/" compat/ 2>/dev/null || true)"

	if [ -z "$subjects" ]; then
		printf 'Version bump only; no changes to this driver.\n'
	else
		printf '%s\n' "$subjects"
	fi
}

for d in "${DRIVERS[@]}"; do
	changelog="$REPO_ROOT/$d/debian/changelog"
	[ -f "$changelog" ] || { echo "error: missing $changelog" >&2; exit 1; }

	maintainer="$MAINTAINER"
	if [ -z "$maintainer" ]; then
		# Fall back to whoever signed the current top entry.
		maintainer="$(sed -n 's/^ -- \(.*\)  [A-Z][a-z][a-z], .*/\1/p' "$changelog" | head -1)"
	fi
	[ -n "$maintainer" ] || { echo "error: no maintainer; set DEBFULLNAME/DEBEMAIL" >&2; exit 1; }

	current="$(cd "$REPO_ROOT/$d" && dpkg-parsechangelog -SVersion)"

	tmp="$(mktemp)"
	{
		printf '%s-xdp-dkms (%s) unstable; urgency=medium\n\n' "$d" "$VERSION"
		# Wrap at 76 columns with a 4-space continuation indent.
		bullets "$d" | while IFS= read -r subject; do
			printf '  * %s\n' "$subject" | fold -s -w 76 | sed '2,$s/^/    /'
		done
		printf '\n -- %s  %s\n' "$maintainer" "$DATE"
		if [ "$current" = "$VERSION" ]; then
			# Drop the entry being replaced: print from the 2nd stanza on.
			awk 'NR > 1 && /^[^[:space:]].*\(.*\).*;/ { found = 1 } found' "$changelog" \
				| sed '1s/^/\n/'
		else
			printf '\n'
			cat "$changelog"
		fi
	} > "$tmp"
	mv "$tmp" "$changelog"

	echo "$d: $current -> $VERSION"
done
