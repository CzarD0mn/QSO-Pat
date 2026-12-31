#!/usr/bin/env bash
# Install ardopcf (ARDOP soft modem). Each choice replaces the installed one.
#   usage: install-ardop.sh [--force] [--prebuilt | --latest | --source]
#
#   (default)   for Install all: keep an installed ardopcf of the shipped
#               version or newer; else the prebuilt one (or build the
#               shipped version here if the package has none)
#   --prebuilt  the ardopcf ZeroLink's package carries (ARDOP_REF, built by
#               packaging/build-deb.sh from ARDOP_COMMIT): ready in seconds
#   --latest    if GitHub has an ardopcf release newer than ARDOP_REF, build
#               it here (the CardputerZero may run out of memory)
#   --source    build ARDOP_REF here
source "$(dirname "$0")/lib/common.sh"
need_root "$@"
check_os

force=0; how=auto
for a in "$@"; do
  case "$a" in
    --force) force=1 ;;
    --prebuilt) how=prebuilt ;;
    --latest) how=latest ;;
    --source) how=source ;;
    *) die "unknown option $a (usage: install-ardop.sh [--force] [--prebuilt | --latest | --source])" ;;
  esac
done

# "ardopcf Version 1.0.4.1.3 (https://...)" -> 1.0.4.1.3
ardop_version() { "$1" -h 2>&1 | sed -n 's/^ardopcf Version \([0-9.]*\).*/\1/p' | head -1; }
# true if version $1 is at least $2
version_ge() { [[ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | head -1)" == "$2" ]]; }

installed=""
if command -v ardopcf >/dev/null; then installed=$(ardop_version "$(command -v ardopcf)"); fi
prebuilt="${ZL_PREBUILT_ARDOP:-/usr/lib/zerolink/ardopcf}"

if [[ $how == auto ]]; then
  if [[ -n "$installed" && $force -eq 0 ]] && version_ge "$installed" "$ARDOP_REF"; then
    say "ardopcf $installed already installed"
    exit 0
  fi
  if [[ -x "$prebuilt" ]]; then
    how=prebuilt
  else
    warn "No prebuilt ardopcf at $prebuilt (ZeroLink not installed from its package?): building $ARDOP_REF here."
    how=source
  fi
fi

build_ref="$ARDOP_REF"
if [[ $how == latest ]]; then
  apt_install git ca-certificates
  say "Looking for ardopcf releases newer than $ARDOP_REF on GitHub"
  tags=$(git ls-remote --tags --refs "$ARDOP_REPO" 2>/dev/null | sed 's|.*refs/tags/||') \
    || die "Could not read ardopcf's releases from $ARDOP_REPO (network or DNS?)"
  [[ -n "$tags" ]] || die "Could not read ardopcf's releases from $ARDOP_REPO (network or DNS?)"
  newest=""
  while read -r t; do
    [[ "$t" =~ ^[0-9]+(\.[0-9]+)+$ ]] || continue          # releases only, no betas
    [[ " $ARDOP_SKIP_TAGS " == *" $t "* ]] && continue      # misnumbered, withdrawn
    version_ge "$ARDOP_REF" "$t" && continue                # not newer than shipped
    if [[ -z "$newest" ]] || version_ge "$t" "$newest"; then newest="$t"; fi
  done <<<"$tags"
  if [[ -z "$newest" ]]; then
    say "No ardopcf newer than $ARDOP_REF on GitHub: the prebuilt one is the newest. Nothing changed."
    exit 0
  fi
  if [[ "$installed" == "$newest" && $force -eq 0 ]]; then
    say "ardopcf $newest, the newest on GitHub, is already installed"
    exit 0
  fi
  say "ardopcf $newest is on GitHub (newer than the shipped $ARDOP_REF): building it. Not tested with ZeroLink."
  build_ref="$newest"; how=source
fi

if [[ $how == prebuilt ]]; then
  [[ -x "$prebuilt" ]] || die "No prebuilt ardopcf at $prebuilt: install ZeroLink's package, or build one (--source)."
  [[ "$(ardop_version "$prebuilt")" == "$ARDOP_REF" ]] \
    || die "The prebuilt ardopcf is not version $ARDOP_REF: $("$prebuilt" -h 2>&1 | head -1)"
  apt_install alsa-utils
  say "Installing the prebuilt ardopcf $ARDOP_REF${installed:+ in place of $installed} (nothing to compile)"
  install -D -m 755 "$prebuilt" "$ZL_PREFIX/bin/ardopcf"
  rm -rf "$ZL_PREFIX/share/doc/ardopcf"; mkdir -p "$ZL_PREFIX/share/doc/ardopcf"
  cp -r /usr/share/doc/zerolink/ardopcf/. "$ZL_PREFIX/share/doc/ardopcf/" 2>/dev/null || true
else
  is_cardputer && warn "Building ardopcf on a CardputerZero can run it out of memory; the prebuilt ardopcf is the safer choice."
  apt_install build-essential git ca-certificates libasound2-dev alsa-utils
  src=$(git_checkout "$ARDOP_REPO" "$build_ref" ardop)
  commit=$(git -C "$src" rev-parse HEAD)
  if [[ "$build_ref" == "$ARDOP_REF" && "$commit" != "$ARDOP_COMMIT" ]]; then
    die "ardopcf $ARDOP_REF is commit $commit on GitHub, not the pinned $ARDOP_COMMIT: not building it."
  fi
  say "Building ardopcf $build_ref (commit ${commit:0:12}, make -j$(make_jobs))"
  warn_low_memory
  # ARDOP_CFLAGS (versions.env) lets GCC 14 build ardopcf 1.0.4.1.3.
  make -C "$src" -j"$(make_jobs)" CFLAGS="$ARDOP_CFLAGS" \
    || build_failed "ardopcf $build_ref"
  [[ "$(ardop_version "$src/ardopcf")" == "$build_ref" ]] \
    || die "The ardopcf built from $build_ref reports: $("$src/ardopcf" -h 2>&1 | head -1)"
  install -D -m 755 "$src/ardopcf" "$ZL_PREFIX/bin/ardopcf"
  rm -rf "$ZL_PREFIX/share/doc/ardopcf"; mkdir -p "$ZL_PREFIX/share/doc/ardopcf"
  cp -r "$src/docs/." "$ZL_PREFIX/share/doc/ardopcf/" 2>/dev/null || true
  cp "$src/LICENSE" "$ZL_PREFIX/share/doc/ardopcf/" 2>/dev/null || true
fi

add_user_to_groups "$(target_user)" audio dialout plugdev gpio
say "Installed: $("$ZL_PREFIX/bin/ardopcf" -h 2>&1 | head -1)"
