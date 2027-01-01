#!/usr/bin/env bash
# Build the QSO-Pat .deb, but only after every check has passed.
#
#   packaging/build-deb.sh test        test build:        0.6.3~git20261208.1624.d65fc83
#   packaging/build-deb.sh rc [N]      release candidate: 0.6.3~rcN (default: one past the v0.6.3-rc* tags)
#   packaging/build-deb.sh release     release:           0.6.3
#
#   --out DIR      where the .deb goes (default: dist/)
#   --offline      skip the store's online policy scripts (test builds only)
#   --no-valgrind  skip valgrind (test builds only)
#
# Debian orders these test < rc < release, so a release candidate replaces a
# test build and the release replaces its candidates. The base version is
# VERSION in the Makefile (and "version" in app-builder.json).
#
# QSO-Pat targets ARM devices only (the CardputerZero and the uConsole), so
# packages are arm64 and are built on an arm64 Debian 13 machine.
#
# The gate. Any failure stops here and no .deb is written:
#   1. rc / release: a clean git tree, so the package is exactly one commit
#   2. compile everything with -Werror (a warning is an error)
#   3. the unit tests (tests/tests.c): every check passes
#   4. shellcheck on every script
#   5. the unit tests again under valgrind: no memory errors, no leaks
#   6. build the prebuilt ardopcf from its pinned commit,
#      package it all, then run the packaged binaries: version, scripts, doctor
#   7. packaging/store-check.py: the CardputerZero store's rules, and its own
#      policy scripts (required online for rc / release)
# Building needs: build-essential pkg-config dpkg-dev libncurses-dev
# libcjson-dev libvterm-dev zlib1g-dev libasound2-dev git shellcheck valgrind
# python3, and the network (ardopcf's source; QSO_PAT_ARDOP_SRC=<checkout>
# uses a local one).
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"

if [[ -t 1 ]]; then _g=$'\e[1;32m'; _r=$'\e[1;31m'; _n=$'\e[0m'; else _g=""; _r=""; _n=""; fi
say()  { printf '%s==>%s %s\n' "$_g" "$_n" "$*"; }
fail() { printf '%sxx%s  %s\n    No package was built.\n' "$_r" "$_n" "$*" >&2; exit 1; }
usage() { sed -n '2,29p' "$0"; exit "${1:-0}"; }

channel="${1:-}"; [[ $# -gt 0 ]] && shift
case "$channel" in
  test|rc|release) ;;
  -h|--help) usage 0 ;;
  *) usage 2 ;;
esac
rcnum=""
if [[ $channel == rc && "${1:-}" =~ ^[0-9]+$ ]]; then rcnum=$1; shift; fi
out="$root/dist"; offline=0; novg=0
while [[ $# -gt 0 ]]; do
  case "$1" in
    --out) out="$(mkdir -p "$2" && cd "$2" && pwd)"; shift ;;
    --offline) offline=1 ;;
    --no-valgrind) novg=1 ;;
    -h|--help) usage 0 ;;
    *) echo "unknown option $1" >&2; usage 2 ;;
  esac
  shift
done
if [[ $channel != test ]]; then
  [[ $offline -eq 0 ]] || fail "--offline is for test builds: a $channel must pass the store's own checks"
  [[ $novg -eq 0 ]] || fail "--no-valgrind is for test builds: a $channel must pass valgrind"
fi

arch=$(dpkg --print-architecture 2>/dev/null || echo unknown)
[[ $arch == arm64 ]] || fail "packages are arm64 only (CardputerZero, uConsole); this machine is $arch. Build on the device or another arm64 Debian 13 machine."

for t in make cc objdump pkg-config dpkg-deb dpkg-shlibdeps python3 shellcheck git; do
  command -v "$t" >/dev/null || fail "$t is needed (sudo apt install build-essential pkg-config dpkg-dev shellcheck python3 git)"
done
[[ -f /usr/include/alsa/asoundlib.h ]] || fail "libasound2-dev is needed for ardopcf (sudo apt install libasound2-dev)"
[[ $novg -eq 1 ]] || command -v valgrind >/dev/null || fail "valgrind is needed (sudo apt install valgrind)"

base=$(sed -n 's/^VERSION *:= *//p' Makefile)
[[ -n "$base" ]] || fail "no VERSION in the Makefile"
ab_ver=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' app-builder.json)
[[ "$ab_ver" == "$base" ]] || fail "app-builder.json version $ab_ver != Makefile VERSION $base"

git_ok=0; commit=unknown; dirty=""
if git rev-parse --git-dir >/dev/null 2>&1; then
  git_ok=1
  commit=$(git rev-parse --short=7 HEAD)
  [[ -z "$(git status --porcelain)" ]] || dirty=1
fi

# 1. which version, and is the tree right for it
now=$(date +%s)
case "$channel" in
  test)
    when=$(date -u -d "@$now" +%Y%m%d.%H%M)
    debver="${base}~git${when}.${commit}${dirty:+.dirty}"
    ;;
  rc|release)
    [[ $git_ok -eq 1 ]] || fail "a $channel is built from a git checkout"
    [[ -z "$dirty" ]] || fail "uncommitted changes: commit them first (git status), a $channel is one commit"
    if [[ $channel == rc ]]; then
      if [[ -z "$rcnum" ]]; then
        last=$(git tag -l "v${base}-rc*" | sed -n "s/^v${base//./\\.}-rc\([0-9]*\)$/\1/p" | sort -n | tail -1)
        rcnum=$(( ${last:-0} + 1 ))
      fi
      debver="${base}~rc${rcnum}"
    else
      debver="$base"
    fi
    ;;
esac
name="qso-pat_${debver}_${arch}.deb"
say "Building $name ($channel) from ${commit}${dirty:+ with uncommitted changes}"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
built=$(date -u -d "@$now" '+%Y-%m-%d %H:%M UTC')
mk=(make VERSION="$debver" EXTRA_CFLAGS=-Werror CHANNEL="$channel" COMMIT="$commit${dirty:+-dirty}" BUILT="$built")

# 2. build, warnings as errors
say "[2/7] Compiling with -Werror"
make clean >/dev/null
"${mk[@]}" -j"$(nproc)" all build/test_qso-pat >"$work/build.log" 2>&1 || { tail -30 "$work/build.log"; fail "the build failed"; }

# 3. unit tests
say "[3/7] Unit tests"
if ! (cd tests && ../build/test_qso-pat) >"$work/test.log" 2>&1; then
  tail -30 "$work/test.log"; fail "unit tests failed"
fi
summary=$(grep -E '^[0-9]+ checks, [0-9]+ failed$' "$work/test.log" | tail -1)
[[ "$summary" =~ ^[0-9]+\ checks,\ 0\ failed$ ]] || { cat "$work/test.log"; fail "unit tests did not report 0 failed"; }
say "      $summary"

# 4. shellcheck
say "[4/7] shellcheck"
"${mk[@]}" lint >"$work/lint.log" 2>&1 || { cat "$work/lint.log"; fail "shellcheck found problems"; }
grep -q 'shellcheck: ok' "$work/lint.log" || { cat "$work/lint.log"; fail "shellcheck did not run"; }

# 5. valgrind
if [[ $novg -eq 1 ]]; then
  say "[5/7] valgrind skipped (--no-valgrind)"
  vg="skipped (--no-valgrind${CI:+, CI})"
else
  say "[5/7] Unit tests under valgrind"
  if ! (cd tests && valgrind -q --leak-check=full --errors-for-leak-kinds=definite --error-exitcode=9 \
        ../build/test_qso-pat) >"$work/valgrind.log" 2>&1; then
    tail -40 "$work/valgrind.log"; fail "valgrind found memory errors or leaks"
  fi
  vg="clean"
fi

# 6. package and smoke-test
say "[6/7] Packaging"
stage="$work/root"
"${mk[@]}" install DESTDIR="$stage" PREFIX=/usr APPLAUNCH=/usr/share/APPLaunch FREEDESKTOP=0 >"$work/install.log" 2>&1 \
  || { cat "$work/install.log"; fail "make install failed"; }
doc="$stage/usr/share/doc/qso-pat"
install -D -m 644 packaging/debian/copyright "$doc/copyright"

# The package carries a prebuilt ardopcf, built here from the pinned commit:
# the CardputerZero can't build it (it runs out of memory). Setup & install
# offers it, or a build from source, on every device (install-ardop.sh).
# shellcheck disable=SC1091 # plain assignments, checked with the install scripts
source scripts/versions.env
say "      prebuilt ardopcf $ARDOP_REF"
asrc="$work/ardop"
if [[ -n "${QSO_PAT_ARDOP_SRC:-}" ]]; then
  cp -a "$QSO_PAT_ARDOP_SRC" "$asrc"
else
  git clone --quiet --depth 1 --branch "$ARDOP_REF" "$ARDOP_REPO" "$asrc" >"$work/ardop.log" 2>&1 \
    || { cat "$work/ardop.log"; fail "could not download ardopcf $ARDOP_REF from $ARDOP_REPO"; }
fi
acommit=$(git -C "$asrc" rev-parse HEAD 2>/dev/null || echo none)
[[ "$acommit" == "$ARDOP_COMMIT" ]] \
  || fail "ardopcf $ARDOP_REF is commit $acommit, expected ARDOP_COMMIT $ARDOP_COMMIT (scripts/versions.env)"
make -C "$asrc" clean >/dev/null 2>&1 || true
make -C "$asrc" -j"$(nproc)" CFLAGS="$ARDOP_CFLAGS" >>"$work/ardop.log" 2>&1 \
  || { tail -30 "$work/ardop.log"; fail "ardopcf $ARDOP_REF did not build"; }
"$asrc/ardopcf" -h 2>&1 | grep -q "Version $ARDOP_REF" \
  || fail "the ardopcf built from $ARDOP_REF does not report Version $ARDOP_REF"
install -D -s -m 755 "$asrc/ardopcf" "$stage/usr/lib/qso-pat/ardopcf"
adoc="$doc/ardopcf"
install -D -m 644 "$asrc/LICENSE" "$adoc/LICENSE"
install -m 644 "$asrc/lib/hid/LICENSE.txt" "$adoc/LICENSE.hidapi"
install -m 644 "$asrc/lib/hid/LICENSE-orig.txt" "$adoc/LICENSE-orig.hidapi"
install -m 644 "$asrc/lib/zf_log/LICENSE" "$adoc/LICENSE.zf_log"
sed -n '1,/\*\//p' "$asrc/lib/rawhid/rawhid.c" >"$adoc/LICENSE.rawhid"
grep -q 'PJRC' "$adoc/LICENSE.rawhid" || fail "rawhid.c's license header was not found"
chmod 644 "$adoc/LICENSE.rawhid"
gzip -9n <README.md >"$doc/README.md.gz"
gzip -9n <Operations.md >"$doc/Operations.md.gz"
maint="${QSO_PAT_MAINTAINER:-$(grep -v '^#' packaging/debian/maintainer | sed '/^$/d' | head -1)}"
stamp=$(if [[ $git_ok -eq 1 ]]; then git log -1 --format=%ct; else date +%s; fi)
subject=$(if [[ $git_ok -eq 1 ]]; then git log -1 --format=%s; else echo "local build"; fi)
{
  echo "qso-pat ($debver) unstable; urgency=medium"
  echo
  echo "  * ${channel} build of ${commit}${dirty:+ (uncommitted changes)}: ${subject}"
  echo
  echo " -- ${maint}  $(date -R -u -d "@$stamp")"
} | gzip -9n >"$doc/changelog.Debian.gz"
chmod 644 "$doc"/*.gz

mkdir -p "$work/shlibs/debian" "$stage/DEBIAN"
printf 'Source: qso-pat\n\nPackage: qso-pat\nArchitecture: any\n' >"$work/shlibs/debian/control"
deps=$(cd "$work/shlibs" && dpkg-shlibdeps -O -e"$stage/usr/bin/qso-pat" -e"$stage/usr/lib/qso-pat/ardopcf" 2>/dev/null | sed -n 's/^shlibs:Depends=//p')
[[ -n "$deps" ]] || fail "dpkg-shlibdeps found no dependencies"
[[ "$deps" == *libasound2* ]] || fail "the package must depend on libasound2 (the prebuilt ardopcf needs it): $deps"
# libvterm is built in (Makefile VTERM_STATIC): devices that can't install
# libvterm0 must still be able to install the package.
if [[ "$deps" == *libvterm* ]] || objdump -p "$stage/usr/bin/qso-pat" 2>/dev/null | grep -q 'NEEDED.*libvterm'; then
  fail "qso-pat needs libvterm0 at run time; it must be linked statically (VTERM_STATIC=1)"
fi
size=$(du -sk --apparent-size "$stage" | cut -f1)
sed -e "s|@VERSION@|$debver|" -e "s|@ARCH@|$arch|" -e "s|@MAINTAINER@|$maint|" -e "s|@SIZE@|$size|" \
    -e "s|@DEPENDS@|$deps|" packaging/debian/control.in >"$stage/DEBIAN/control"
install -m 755 packaging/debian/postinst "$stage/DEBIAN/postinst"
(cd "$stage" && find usr -type f -print0 | LC_ALL=C sort -z | xargs -0 md5sum) >"$stage/DEBIAN/md5sums"
chmod 644 "$stage/DEBIAN/md5sums"
SOURCE_DATE_EPOCH=$stamp dpkg-deb --root-owner-group -Zxz --build "$stage" "$work/$name" >/dev/null

x="$work/extract"
dpkg-deb -x "$work/$name" "$x"
got=$("$x/usr/bin/qso-pat" version)
[[ "$got" == "QSO-Pat $debver" ]] || fail "packaged binary says '$got', expected 'QSO-Pat $debver'"
about=$("$x/usr/bin/qso-pat" about) || fail "the packaged 'qso-pat about' failed"
for want in "  $debver" "  commit $commit${dirty:+-dirty}" "  built  $built"; do
  grep -qxF -- "$want" <<<"$about" || { echo "$about"; fail "the About text has no line '$want'"; }
done
case "$channel" in test) want="test build" ;; rc) want="release candidate" ;; *) want="release" ;; esac
[[ "${about%%$'\n'*}" == "QSO-Pat $base, $want" ]] || { echo "$about"; fail "the About text does not say '$want'"; }
"$x/usr/lib/qso-pat/ardopcf" -h 2>&1 | grep -q "Version $ARDOP_REF" \
  || fail "the packaged ardopcf does not report Version $ARDOP_REF"
[[ -f "$x/usr/share/doc/qso-pat/ardopcf/LICENSE" ]] || fail "the packaged ardopcf has no license file"
for s in "$x"/usr/share/qso-pat/scripts/*.sh "$x"/usr/share/qso-pat/scripts/lib/*.sh; do
  bash -n "$s" || fail "bad shell syntax in the packaged $(basename "$s")"
done
mkdir -p "$work/home"
set +e
HOME="$work/home" XDG_CONFIG_HOME="$work/home/.config" XDG_STATE_HOME="$work/home/.state" \
  XDG_DATA_HOME="$work/home/.data" "$x/usr/bin/qso-pat" doctor >"$work/doctor.log" 2>&1
rc=$?
set -e
[[ $rc -le 1 ]] || { cat "$work/doctor.log"; fail "the packaged 'qso-pat doctor' crashed (exit $rc)"; }
grep -qx "Scripts: $x/usr/share/qso-pat/scripts" "$work/doctor.log" \
  || { cat "$work/doctor.log"; fail "the packaged binary does not find its scripts in /usr/share/qso-pat"; }
grep -qx 'Exec=/usr/bin/qso-pat' "$x/usr/share/APPLaunch/applications/qso-pat.desktop" \
  || fail "the launcher entry does not run /usr/bin/qso-pat"
HOME="$work/home" XDG_CONFIG_HOME="$work/home/.config" XDG_STATE_HOME="$work/home/.state" \
  XDG_DATA_HOME="$work/home/.data" "$x/usr/bin/qso-pat" desktop >"$work/desktop.log" 2>&1 \
  || { cat "$work/desktop.log"; fail "the packaged 'qso-pat desktop' failed"; }
grep -qx "Icon=$x/usr/share/qso-pat/qso-pat.png" "$work/home/.data/applications/qso-pat.desktop" \
  || fail "the desktop menu entry does not use the packaged icon (/usr/share/qso-pat/qso-pat.png)"

# 7. store rules
say "[7/7] CardputerZero store checks"
sc=(python3 packaging/store-check.py "$work/$name")
[[ $offline -eq 1 ]] && sc+=(--offline)
[[ $channel != test ]] && sc+=(--require-online)
if ! "${sc[@]}" >"$work/store.log" 2>&1; then
  cat "$work/store.log"; fail "the package does not meet the store's rules"
fi
cat "$work/store.log"

mkdir -p "$out"
mv "$work/$name" "$out/$name"
(cd "$out" && sha256sum "$name" >"$name.sha256")
{
  echo "package:   $name"
  echo "channel:   $channel"
  echo "commit:    $commit${dirty:+ (uncommitted changes)}"
  echo "built:     $(date -u +%Y-%m-%dT%H:%M:%SZ) on $(uname -m), $(cc --version | head -1)"
  echo "tests:     $summary"
  echo "warnings:  none (-Werror)"
  echo "shellcheck: ok"
  echo "valgrind:  $vg"
  echo "ardopcf:   $ARDOP_REF (commit ${ARDOP_COMMIT:0:12}), prebuilt (usr/lib/qso-pat/ardopcf)"
  echo "smoke:     version, about, scripts, doctor, launcher entry, ardopcf"
  echo "store:     $(tail -1 "$work/store.log")"
  echo "sha256:    $(cut -d' ' -f1 "$out/$name.sha256")"
} >"$out/$name.build-info.txt"

say "All checks passed: $out/$name"
case "$channel" in
  test)
    echo "    Install on the device: sudo apt install ./$name"
    echo "    Test builds are for testing only: don't publish them to the store." ;;
  rc)
    echo "    1. Test it on the CardputerZero: sudo apt install ./$name"
    echo "    2. When it works: git tag v${base}-rc${rcnum} && git push origin v${base}-rc${rcnum}"
    echo "    3. Store (optional for an RC): czdev publish --deb dist/$name   (docs/PACKAGING.md)" ;;
  release)
    echo "    1. Test it on the CardputerZero: sudo apt install ./$name"
    echo "    2. When it works: git tag v${base} && git push origin v${base}"
    echo "    3. Store: czdev publish --deb dist/$name   (docs/PACKAGING.md)" ;;
esac
