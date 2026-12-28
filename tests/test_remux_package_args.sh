#!/usr/bin/env bash
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
root="$(mktemp -d "${TMPDIR:-/tmp}/arachnel-remux-args-XXXXXXXX")"
echo "scratch=${root}"
mkdir -p "${root}/bin" "${root}/stub" "${root}/libs" "${root}/headers/libavformat" \
  "${root}/headers/libavcodec" "${root}/headers/libavutil"
touch "${root}/headers/libavformat/avformat.h" "${root}/headers/libavcodec/avcodec.h" \
  "${root}/headers/libavutil/avutil.h" "${root}/headers/libavutil/avconfig.h"
touch "${root}/libs/libavformat.so" "${root}/libs/libavcodec.so" "${root}/libs/libavutil.so"
cat > "${root}/stub/CMakeLists.txt" <<'EOF'
cmake_minimum_required(VERSION 3.20)
project(remux_option_test LANGUAGES NONE)
option(ARACHNEL_ENABLE_TRAILER_REMUX "" OFF)
if(DEFINED ENV{TEST_FORCE_OFF} AND "$ENV{TEST_FORCE_OFF}" STREQUAL "1")
  set(ARACHNEL_ENABLE_TRAILER_REMUX OFF CACHE BOOL "" FORCE)
endif()
EOF
export TEST_ROOT="${root}" TEST_REAL_CMAKE="$(command -v cmake)" TEST_REAL_PKG="$(command -v pkg-config || true)"
cat > "${root}/bin/cmake" <<'EOF'
#!/usr/bin/env bash
printf '%s\n' "$@" >> "$TEST_ARGS_LOG"
if [[ "${1:-}" == --build ]]; then exit 97; fi
args=("$@")
for ((i=0;i<${#args[@]};i++)); do
  if [[ "${args[i]}" == -S ]]; then args[i+1]="$TEST_ROOT/stub"; fi
  if [[ "${args[i]}" == -G ]]; then args[i+1]='Unix Makefiles'; fi
done
exec "$TEST_REAL_CMAKE" "${args[@]}"
EOF
cat > "${root}/bin/pkg-config" <<'EOF'
#!/usr/bin/env bash
if [[ "${TEST_PKG_MODE:-ok}" == real ]]; then exec "$TEST_REAL_PKG" "$@"; fi
if [[ "${TEST_PKG_MODE:-ok}" == missing ]]; then exit 1; fi
case "$1" in
  --exists) exit 0;;
  --variable=includedir) printf '%s\n' "$TEST_ROOT/headers";;
  --variable=libdir) printf '%s\n' "$TEST_ROOT/libs";;
  --modversion)
    if [[ "${TEST_PKG_MODE:-ok}" == malformed ]]; then echo unknown; exit; fi
    if [[ "${TEST_PKG_MODE:-ok}" == incompatible && "$2" == libavutil ]]; then echo 57.1.1; exit; fi
    case "$2" in libavformat) echo 60.16.100;; libavcodec) echo 60.31.102;; libavutil) echo 58.29.100;; *) exit 1;; esac;;
  *) exit 1;;
esac
EOF
chmod +x "${root}/bin/cmake" "${root}/bin/pkg-config"
export PATH="${root}/bin:${PATH}" BUILD_DIR="${root}/build" DIST_DIR="${root}/dist"
export FETCHCONTENT_BASE_DIR="${root}/fetch" TEST_PKG_MODE=ok
unset PKG_CONFIG
case_number=0
run_case() {
  local expected="$1"; shift
  case_number=$((case_number + 1))
  export TEST_ARGS_LOG="${root}/args-${case_number}.log"
  local log="${root}/case-${case_number}.log"
  : > "${TEST_ARGS_LOG}"
  printf '%q ' "$@" > "${root}/case-${case_number}.meta"
  printf '\n' >> "${root}/case-${case_number}.meta"
  set +e
  "$@" bash "${repo}/scripts/ci/package-appimage.sh" > "${log}" 2>&1
  local status=$?
  set -e
  if [[ "${status}" != "${expected}" ]]; then cat "${log}"; echo "unexpected exit ${status}, expected ${expected}" >&2; exit 1; fi
}
cache_mode() { grep -Fxq "ARACHNEL_ENABLE_TRAILER_REMUX:BOOL=$1" "${root}/build/CMakeCache.txt"; }
run_case 97 env ARACHNEL_ENABLE_TRAILER_REMUX=ON
cache_mode ON
grep -Fxq -- '-UARACHNEL_FFMPEG_INCLUDE_DIR' "${TEST_ARGS_LOG}"
grep -Fxq -- '-UFFMPEG_*' "${TEST_ARGS_LOG}"
grep -Fxq -- "-DPKG_CONFIG_EXECUTABLE:FILEPATH=${root}/bin/pkg-config" "${TEST_ARGS_LOG}"
printf '%s\n' 'ARACHNEL_FFMPEG_INCLUDE_DIR:PATH=/stale-sdk' >> "${root}/build/CMakeCache.txt"
printf '%s\n' 'FFMPEG_LIBRARIES:STRING=stale' '__pkg_config_checked_FFMPEG:INTERNAL=1' >> "${root}/build/CMakeCache.txt"
printf '%s\n' 'PKG_CONFIG_EXECUTABLE:FILEPATH=/stale-pkg-config' 'PKG_CONFIG_ARGN:STRING=--stale' >> "${root}/build/CMakeCache.txt"
run_case 97 env -u ARACHNEL_ENABLE_TRAILER_REMUX TEST_PKG_MODE=missing
cache_mode OFF
! grep -q '^ARACHNEL_FFMPEG_INCLUDE_DIR:' "${root}/build/CMakeCache.txt"
! grep -qE '^(FFMPEG_LIBRARIES|__pkg_config_checked_FFMPEG):' "${root}/build/CMakeCache.txt"
! grep -qE '^(PKG_CONFIG_EXECUTABLE|PKG_CONFIG_ARGN):' "${root}/build/CMakeCache.txt"
run_case 97 env ARACHNEL_ENABLE_TRAILER_REMUX=off
cache_mode OFF
run_case 1 env ARACHNEL_ENABLE_TRAILER_REMUX=maybe
! grep -q '^--build$' "${TEST_ARGS_LOG}"
run_case 1 env ARACHNEL_ENABLE_TRAILER_REMUX=ON TEST_PKG_MODE=missing
! grep -q '^--build$' "${TEST_ARGS_LOG}"
run_case 1 env ARACHNEL_ENABLE_TRAILER_REMUX=ON PKG_CONFIG="${root}/missing-pkg-config"
! grep -q '^--build$' "${TEST_ARGS_LOG}"
run_case 1 env ARACHNEL_ENABLE_TRAILER_REMUX=ON TEST_PKG_MODE=incompatible
! grep -q '^--build$' "${TEST_ARGS_LOG}"
run_case 1 env ARACHNEL_ENABLE_TRAILER_REMUX=ON TEST_PKG_MODE=malformed
rm -- "${root}/headers/libavformat/avformat.h"
run_case 1 env ARACHNEL_ENABLE_TRAILER_REMUX=ON
touch "${root}/headers/libavformat/avformat.h"
rm -- "${root}/headers/libavutil/avconfig.h"
run_case 1 env ARACHNEL_ENABLE_TRAILER_REMUX=ON
touch "${root}/headers/libavutil/avconfig.h"
rm -- "${root}/libs/libavcodec.so"
run_case 1 env ARACHNEL_ENABLE_TRAILER_REMUX=ON
touch "${root}/libs/libavcodec.so"
run_case 1 env ARACHNEL_ENABLE_TRAILER_REMUX=ON TEST_FORCE_OFF=1
! grep -q '^--build$' "${TEST_ARGS_LOG}"
if [[ -n "${TEST_REAL_PKG}" ]] && "${TEST_REAL_PKG}" --exists libavformat libavcodec libavutil; then
  real_majors=()
  real_headers=yes
  for module in libavformat libavcodec libavutil; do
    version="$("${TEST_REAL_PKG}" --modversion "${module}")"
    include_dir="$("${TEST_REAL_PKG}" --variable=includedir "${module}")"
    library_dir="$("${TEST_REAL_PKG}" --variable=libdir "${module}")"
    real_majors+=("${version%%.*}")
    [[ "${version}" =~ ^[0-9]+\.[0-9]+(\.[0-9]+)?$ ]] || real_headers=no
    [[ -f "${include_dir}/${module}/${module#lib}.h" ]] || real_headers=no
    [[ -f "${library_dir}/${module}.so" || -f "${library_dir}/${module}.a" ]] || real_headers=no
  done
  [[ -f "$("${TEST_REAL_PKG}" --variable=includedir libavutil)/libavutil/avconfig.h" ]] || real_headers=no
  if [[ "${real_headers}" == yes ]] &&
     [[ "${real_majors[*]}" == "60 60 58" || "${real_majors[*]}" == "61 61 59" ]]; then
    run_case 97 env ARACHNEL_ENABLE_TRAILER_REMUX=ON TEST_PKG_MODE=real
    cache_mode ON
  else
    run_case 1 env ARACHNEL_ENABLE_TRAILER_REMUX=ON TEST_PKG_MODE=real
  fi
fi
echo "PASS: default OFF, ON, ON-to-OFF, invalid/missing SDK, incompatible versions and cache guard"
