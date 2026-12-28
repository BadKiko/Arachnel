#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cxx="${1:-c++}"
root="$(mktemp -d "${TMPDIR:-/tmp}/arachnel-xcb-test-XXXXXXXX")"
trap 'rm -rf -- "$root"' EXIT
mkdir -p "$root/host" "$root/fallback" "$root/broken" "$root/link-only" "$root/host-dependent" "$root/empty"

"$cxx" -std=c++17 "$repo/tests/test_xcb_fallback.cpp" -ldl -o "$root/probe"
printf 'int marker(void) { return 1; }\n' > "$root/library.cpp"
for name in libarachnel-pkg1-util.so.1 libarachnel-pkg1-image.so.0 \
            libarachnel-pkg1-render.so.0 libarachnel-pkg1-cursor.so.0; do
  "$cxx" -shared -fPIC "$root/library.cpp" -Wl,-soname,"$name" -o "$root/fallback/$name"
done
cp "$root/fallback/libarachnel-pkg1-cursor.so.0" "$root/host/"

echo 'Host library present:'
LD_LIBRARY_PATH="$root/host" "$root/probe" "$root/fallback" yes "$root/host"
echo 'Host library absent:'
env -u LD_LIBRARY_PATH "$root/probe" "$root/fallback" yes "$root/fallback"
echo 'No host or packaged fallback:'
env -u LD_LIBRARY_PATH "$root/probe" "$root/empty" no ignored

printf 'extern int marker(void); int force_dep(void) { return marker(); }\n' > "$root/host-dependent.cpp"
"$cxx" -shared -fPIC "$root/host-dependent.cpp" "$root/fallback/libarachnel-pkg1-image.so.0" \
  -Wl,-soname,libarachnel-pkg1-cursor.so.0 -o "$root/host-dependent/libarachnel-pkg1-cursor.so.0"
echo 'Host cursor with missing client utility keeps the host cursor:'
LD_LIBRARY_PATH="$root/host-dependent" "$root/probe" "$root/fallback" yes "$root/host-dependent"

printf 'extern "C" int missing_dependency(void) { return 1; }\n' > "$root/dependency.cpp"
"$cxx" -shared -fPIC "$root/dependency.cpp" -Wl,-soname,libarachnel-pkg1-missing.so.0 \
  -o "$root/link-only/libarachnel-pkg1-missing.so.0"
printf 'extern "C" int missing_dependency(void); int force_dep(void) { return missing_dependency(); }\n' > "$root/broken.cpp"
"$cxx" -shared -fPIC "$root/broken.cpp" "$root/link-only/libarachnel-pkg1-missing.so.0" \
  -Wl,-soname,libarachnel-pkg1-cursor.so.0 -o "$root/broken/libarachnel-pkg1-cursor.so.0"
echo 'Host library with missing unrelated dependency is not replaced:'
LD_LIBRARY_PATH="$root/broken" "$root/probe" "$root/fallback" no ignored
echo 'All loader cases passed.'
