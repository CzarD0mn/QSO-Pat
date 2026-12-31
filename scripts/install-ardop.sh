#!/usr/bin/env bash
# Install ardopcf (ARDOP soft modem).
#   usage: install-ardop.sh [--force] [--source | --prebuilt]
#
# On the CardputerZero and the uConsole alike, Setup & install offers both:
#   (default)   the ardopcf ZeroLink's package carries, built from the same
#               pinned source by packaging/build-deb.sh: ready in seconds.
#               Built here instead only if the package has none.
#   --prebuilt  that one, or fail if the package has none
#   --source    build ardopcf here (the CardputerZero may run out of memory)
# --prebuilt and --source replace whatever ardopcf is installed; the default
# keeps an installed ardopcf of the pinned version.
source "$(dirname "$0")/lib/common.sh"
need_root "$@"
check_os

force=0; how=auto
for a in "$@"; do
  case "$a" in
    --force) force=1 ;;
    --source) how=source ;;
    --prebuilt) how=prebuilt ;;
    *) die "unknown option $a (usage: install-ardop.sh [--force] [--source | --prebuilt])" ;;
  esac
done
if command -v ardopcf >/dev/null && [[ $force -eq 0 && $how == auto ]]; then
  if ardopcf -h 2>&1 | grep -q "Version $ARDOP_REF"; then
    say "ardopcf $ARDOP_REF already installed"
    exit 0
  fi
fi

prebuilt="${ZL_PREBUILT_ARDOP:-/usr/lib/zerolink/ardopcf}"
if [[ $how == auto ]]; then
  if [[ -x "$prebuilt" ]]; then
    how=prebuilt
  else
    warn "No prebuilt ardopcf at $prebuilt (ZeroLink not installed from its package?): building it here."
    how=source
  fi
fi
if [[ $how == source ]] && is_cardputer; then
  warn "Building ardopcf on a CardputerZero can run it out of memory; the prebuilt ardopcf (ARDOP modem) is the safer choice."
fi

if [[ $how == prebuilt ]]; then
  [[ -x "$prebuilt" ]] || die "No prebuilt ardopcf at $prebuilt: install ZeroLink's package, or use --source."
  "$prebuilt" -h 2>&1 | grep -q "Version $ARDOP_REF" \
    || die "The prebuilt ardopcf is not version $ARDOP_REF: $("$prebuilt" -h 2>&1 | head -1)"
  apt_install alsa-utils
  say "Installing the prebuilt ardopcf $ARDOP_REF (built with ZeroLink's package, nothing to compile)"
  install -D -m 755 "$prebuilt" "$ZL_PREFIX/bin/ardopcf"
  mkdir -p "$ZL_PREFIX/share/doc/ardopcf"
  cp -r /usr/share/doc/zerolink/ardopcf/. "$ZL_PREFIX/share/doc/ardopcf/" 2>/dev/null || true
else
  apt_install build-essential git ca-certificates libasound2-dev alsa-utils
  src=$(git_checkout "$ARDOP_REPO" "$ARDOP_REF" ardop)
  say "Building ardopcf $ARDOP_REF (make -j$(make_jobs))"
  warn_low_memory
  # ARDOP_CFLAGS (versions.env) lets GCC 14 build ardopcf 1.0.4.1.3.
  make -C "$src" -j"$(make_jobs)" CFLAGS="$ARDOP_CFLAGS" \
    || build_failed "ardopcf $ARDOP_REF"
  install -D -m 755 "$src/ardopcf" "$ZL_PREFIX/bin/ardopcf"
  mkdir -p "$ZL_PREFIX/share/doc/ardopcf"
  cp -r "$src/docs/." "$ZL_PREFIX/share/doc/ardopcf/" 2>/dev/null || true
fi

add_user_to_groups "$(target_user)" audio dialout plugdev gpio
say "Installed: $("$ZL_PREFIX/bin/ardopcf" -h 2>&1 | head -1)"
