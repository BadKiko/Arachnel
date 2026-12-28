#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C

appdir="${1:?expected AppDir}"
stage="$(mktemp -d "${TMPDIR:-/tmp}/arachnel-xcb-XXXXXXXX")"
trap 'rm -rf -- "$stage"' EXIT

copy_installed() {
  local package="$1" soname="$2" target="$3" path
  if [[ "$(dpkg-query -W -f='${db:Status-Status} ${Architecture}' "${package}:amd64" 2>/dev/null || true)" != 'installed amd64' ]]; then
    return 1
  fi
  path="/usr/lib/x86_64-linux-gnu/${soname}"
  [[ -f "$path" ]] || return 1
  dpkg-query -L "${package}:amd64" | grep -Fxq "$path" || return 1
  cp -L "$path" "$target"
}

if [[ -n "${ARACHNEL_XCB_CURSOR_DEB:-}" ]]; then
  : "${ARACHNEL_XCB_CURSOR_DEB_SHA256:?set the SHA256 from authenticated apt metadata}"
  [[ "$(dpkg-deb -f "$ARACHNEL_XCB_CURSOR_DEB" Package)" == libxcb-cursor0 ]]
  [[ "$(dpkg-deb -f "$ARACHNEL_XCB_CURSOR_DEB" Architecture)" == amd64 ]]
  printf '%s  %s\n' "$ARACHNEL_XCB_CURSOR_DEB_SHA256" "$ARACHNEL_XCB_CURSOR_DEB" | sha256sum -c
  dpkg-deb -x "$ARACHNEL_XCB_CURSOR_DEB" "$stage/deb"
  cp -L "$stage/deb/usr/lib/x86_64-linux-gnu/libxcb-cursor.so.0" "$stage/libxcb-cursor.so.0"
elif ! copy_installed libxcb-cursor0 libxcb-cursor.so.0 "$stage/libxcb-cursor.so.0"; then
  echo 'WARNING: system libxcb-cursor0:amd64 absent; AppImage will rely on host XCB utilities' >&2
  exit 0
fi

if ! copy_installed libxcb-util1 libxcb-util.so.1 "$stage/libxcb-util.so.1" ||
   ! copy_installed libxcb-image0 libxcb-image.so.0 "$stage/libxcb-image.so.0" ||
   ! copy_installed libxcb-render-util0 libxcb-render-util.so.0 "$stage/libxcb-render-util.so.0"; then
  echo 'WARNING: system XCB utility packages unavailable; omitting the optional fallback' >&2
  exit 0
fi

for name in libxcb-util.so.1 libxcb-image.so.0 libxcb-render-util.so.0 libxcb-cursor.so.0; do
  readelf -h "$stage/$name" | grep -Fq 'Advanced Micro Devices X86-64'
  readelf -d "$stage/$name" | grep -Fq "Library soname: [$name]"
done

dest="$appdir/usr/lib/arachnel-xcb-fallback"
mkdir -p "$dest"
cp "$stage"/libxcb-*.so.* "$dest/"
echo "==> Staged isolated XCB utility fallback in $dest"
