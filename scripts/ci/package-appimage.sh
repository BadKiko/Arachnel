#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="${BUILD_DIR:-${ROOT}/build-linux}"
DIST="${DIST_DIR:-${ROOT}/dist-linux}"
APPDIR="${DIST}/AppDir"
VERSION="${ARACHNEL_VERSION:-dev}"
REMUX_MODE="${ARACHNEL_ENABLE_TRAILER_REMUX:-OFF}"
REMUX_MODE="${REMUX_MODE^^}"
if [[ "${REMUX_MODE}" != ON && "${REMUX_MODE}" != OFF ]]; then
  echo "ERROR: ARACHNEL_ENABLE_TRAILER_REMUX must be ON or OFF" >&2
  exit 1
fi
if [[ "${REMUX_MODE}" == ON ]]; then
  PKG_CONFIG_BIN="$(command -v "${PKG_CONFIG:-pkg-config}" || true)"
  if [[ -z "${PKG_CONFIG_BIN}" ]] || ! "${PKG_CONFIG_BIN}" --exists libavformat libavcodec libavutil; then
    echo "ERROR: remux ON requires pkg-config and FFmpeg development packages" >&2
    exit 1
  fi
  versions=()
  for module in libavformat libavcodec libavutil; do
    version="$("${PKG_CONFIG_BIN}" --modversion "${module}")"
    include_dir="$("${PKG_CONFIG_BIN}" --variable=includedir "${module}")"
    library_dir="$("${PKG_CONFIG_BIN}" --variable=libdir "${module}")"
    if [[ ! "${version}" =~ ^[0-9]+\.[0-9]+(\.[0-9]+)?$ || ! -f "${include_dir}/${module}/${module#lib}.h" ]]; then
      echo "ERROR: invalid version or missing public header for ${module}" >&2
      exit 1
    fi
    if [[ ! -f "${library_dir}/${module}.so" && ! -f "${library_dir}/${module}.a" ]]; then
      echo "ERROR: missing development library for ${module}" >&2
      exit 1
    fi
    versions+=("${version%%.*}")
  done
  if [[ ! -f "$("${PKG_CONFIG_BIN}" --variable=includedir libavutil)/libavutil/avconfig.h" ]] ||
     [[ "${versions[*]}" != "60 60 58" && "${versions[*]}" != "61 61 59" ]]; then
    echo "ERROR: incompatible FFmpeg versions or missing generated avconfig.h" >&2
    exit 1
  fi
fi

export BUILD_DIR="${BUILD}"
export QT_QML_MATERIAL_IMPORT_PATH="${BUILD}/qml_modules"
export QML2_IMPORT_PATH="${BUILD}/qml_modules"

# The container's libs carry `.relr.dyn` sections that linuxdeploy's bundled
# strip does not understand ("unknown type [0x13] section .relr.dyn"), which
# aborts the qt plugin. Stripping is only a size optimization - skip it.
export NO_STRIP="${NO_STRIP:-1}"

echo "==> Configure (Release)"
FETCH_DIR="${FETCHCONTENT_BASE_DIR:-${ROOT}/.cache/fetchcontent}"
mkdir -p "${FETCH_DIR}"

CMAKE_ARGS=(
  -S "${ROOT}"
  -B "${BUILD}"
  -G Ninja
  -DCMAKE_BUILD_TYPE=Release
  -DCMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH:-${QT_ROOT_DIR:-}}"
  -DFETCHCONTENT_BASE_DIR="${FETCH_DIR}"
  -DARACHNEL_VERSION="${VERSION}"
  -DARACHNEL_FAST_BUILD=OFF
  -DARACHNEL_ENABLE_TRAILER_REMUX:BOOL="${REMUX_MODE}"
  -UARACHNEL_FFMPEG_INCLUDE_DIR
  -UARACHNEL_FFMPEG_CONFIG_INCLUDE_DIR
  -UARACHNEL_AVFORMAT_LIBRARY
  -UARACHNEL_AVCODEC_LIBRARY
  -UARACHNEL_AVUTIL_LIBRARY
  '-UFFMPEG_*'
  -U__pkg_config_checked_FFMPEG
  -UPKG_CONFIG_EXECUTABLE
  -UPKG_CONFIG_ARGN
)
if [[ "${REMUX_MODE}" == ON ]]; then
  CMAKE_ARGS+=("-DPKG_CONFIG_EXECUTABLE:FILEPATH=${PKG_CONFIG_BIN}")
fi
if [[ -n "${CMAKE_C_COMPILER_LAUNCHER:-}" ]]; then
  CMAKE_ARGS+=(-DCMAKE_C_COMPILER_LAUNCHER="${CMAKE_C_COMPILER_LAUNCHER}")
fi
if [[ -n "${CMAKE_CXX_COMPILER_LAUNCHER:-}" ]]; then
  CMAKE_ARGS+=(-DCMAKE_CXX_COMPILER_LAUNCHER="${CMAKE_CXX_COMPILER_LAUNCHER}")
fi

cmake "${CMAKE_ARGS[@]}"
if ! grep -Fxq "ARACHNEL_ENABLE_TRAILER_REMUX:BOOL=${REMUX_MODE}" "${BUILD}/CMakeCache.txt"; then
  echo "ERROR: CMake did not configure ARACHNEL_ENABLE_TRAILER_REMUX=${REMUX_MODE}" >&2
  exit 1
fi

echo "==> Build arachnel_app"
cmake --build "${BUILD}" --target arachnel_app -j"$(nproc)"

if [[ -x "${ROOT}/scripts/setup-material-fonts.sh" ]]; then
  bash "${ROOT}/scripts/setup-material-fonts.sh"
fi

APP_BIN="${BUILD}/arachnel_app"
if [[ ! -x "${APP_BIN}" ]]; then
  echo "arachnel_app not found at ${APP_BIN}" >&2
  exit 1
fi

rm -rf "${APPDIR}"
mkdir -p "${APPDIR}/usr/bin" "${DIST}"

cp "${APP_BIN}" "${APPDIR}/usr/bin/arachnel_app"
cp "${ROOT}/packaging/linux/arachnel.desktop" "${APPDIR}/arachnel.desktop"
cp "${ROOT}/resources/icons/png/256.png" "${APPDIR}/arachnel.png"

TOOLS="${DIST}/linuxdeploy"
mkdir -p "${TOOLS}"
LINUXDEPLOY="${TOOLS}/linuxdeploy-x86_64.AppImage"
LINUXDEPLOY_QT="${TOOLS}/linuxdeploy-plugin-qt-x86_64.AppImage"

if [[ ! -x "${LINUXDEPLOY}" ]]; then
  curl -fsSL -o "${LINUXDEPLOY}" \
    https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage
  chmod +x "${LINUXDEPLOY}"
fi

if [[ ! -x "${LINUXDEPLOY_QT}" ]]; then
  curl -fsSL -o "${LINUXDEPLOY_QT}" \
    https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage
  chmod +x "${LINUXDEPLOY_QT}"
fi

export QML_SOURCES_PATHS="${ROOT}/qml:${BUILD}/qml_modules"
# Prefer Qt6 qmake — /usr/bin/qmake may be Qt5 and makes plugin-qt fail.
if [[ -z "${QMAKE:-}" ]]; then
  if [[ -n "${QT_ROOT_DIR:-}" && -x "${QT_ROOT_DIR}/bin/qmake" ]]; then
    export QMAKE="${QT_ROOT_DIR}/bin/qmake"
  elif command -v qmake6 >/dev/null 2>&1; then
    export QMAKE="$(command -v qmake6)"
  fi
fi
echo "==> Using QMAKE=${QMAKE:-<default>}"
if [[ -z "${QMAKE:-}" ]]; then
  echo "ERROR: QMAKE must point to the Qt 6 kit used to build Arachnel" >&2
  exit 1
fi
if [[ "$("${QMAKE}" -query QT_VERSION)" != 6.* ]]; then
  echo "ERROR: QMAKE must select a Qt 6 kit" >&2
  exit 1
fi
QT_LIB_DIR="$("${QMAKE}" -query QT_INSTALL_LIBS)"
export LD_LIBRARY_PATH="${QT_LIB_DIR}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"

install_apprun_hooks() {
  # linuxdeploy sources every script in apprun-hooks/ from its generated AppRun.
  # Never sed the AppRun binary — that corrupts ELF and causes SIGSEGV in ld.so.
  mkdir -p "${APPDIR}/apprun-hooks"
  cat >"${APPDIR}/apprun-hooks/90-arachnel-platform.sh" <<'EOF'
# Prefer xcb when a Wayland QPA plugin is not bundled / breaks on some hosts.
if [ -z "${QT_QPA_PLATFORM:-}" ]; then
  export QT_QPA_PLATFORM=xcb
fi
EOF
}

deploy_qml_modules() {
  local bin_dir="${APPDIR}/usr/bin"
  local lib_dir="${APPDIR}/usr/lib"
  local material_dir="${bin_dir}/qml_modules/Qcm/Material"

  mkdir -p "${bin_dir}" "${lib_dir}"

  if [[ -d "${BUILD}/qml_modules" ]]; then
    echo "==> Copy Qcm.Material (qml_modules)"
    rm -rf "${bin_dir}/qml_modules"
    cp -a "${BUILD}/qml_modules" "${bin_dir}/"
  else
    echo "ERROR: ${BUILD}/qml_modules not found — Qcm.Material will be missing" >&2
    exit 1
  fi

  local material_lib=""
  local search_roots=("${BUILD}")
  if [[ -n "${FETCHCONTENT_BASE_DIR:-}" ]]; then
    search_roots+=("${FETCHCONTENT_BASE_DIR}")
  fi
  search_roots+=("${ROOT}/.cache/fetchcontent")

  for root in "${search_roots[@]}"; do
    [[ -d "${root}" ]] || continue
    if [[ -f "${root}/_deps/qml_material-build/libqml_material.so" ]]; then
      material_lib="${root}/_deps/qml_material-build/libqml_material.so"
      break
    fi
    if [[ -f "${root}/qml_material-build/libqml_material.so" ]]; then
      material_lib="${root}/qml_material-build/libqml_material.so"
      break
    fi
  done
  if [[ -z "${material_lib}" ]]; then
    for root in "${search_roots[@]}"; do
      [[ -d "${root}" ]] || continue
      material_lib="$(find "${root}" -name 'libqml_material.so' -type f 2>/dev/null | head -n1 || true)"
      [[ -n "${material_lib}" ]] && break
    done
  fi
  if [[ -z "${material_lib}" || ! -f "${material_lib}" ]]; then
    echo "ERROR: libqml_material.so not found under ${search_roots[*]}" >&2
    exit 1
  fi
  echo "==> Found libqml_material.so at ${material_lib}"

  echo "==> Copy libqml_material.so → usr/lib and beside QML plugin"
  cp -a "${material_lib}" "${lib_dir}/"
  # Plugin RUNPATH in the build tree points at an absolute path; put a copy next
  # to the plugin and rewrite RPATH to $ORIGIN so dlopen works in the AppImage.
  cp -a "${material_lib}" "${material_dir}/"

  local plugin="${material_dir}/libqml_materialplugin.so"
  if [[ -f "${plugin}" ]]; then
    local patchelf_bin=""
    if command -v patchelf >/dev/null 2>&1; then
      patchelf_bin="$(command -v patchelf)"
    elif [[ -x /tmp/patchelf-bin/bin/patchelf ]]; then
      patchelf_bin=/tmp/patchelf-bin/bin/patchelf
    else
      echo "==> Fetch portable patchelf"
      mkdir -p /tmp/patchelf-bin
      curl -fsSL -o /tmp/patchelf-bin/patchelf.tar.gz \
        https://github.com/NixOS/patchelf/releases/download/0.18.0/patchelf-0.18.0-x86_64.tar.gz
      tar -xzf /tmp/patchelf-bin/patchelf.tar.gz -C /tmp/patchelf-bin
      patchelf_bin=/tmp/patchelf-bin/bin/patchelf
    fi
    echo "==> patchelf QML plugin RPATH → \$ORIGIN"
    "${patchelf_bin}" --set-rpath '$ORIGIN:$ORIGIN/../../../../lib' "${plugin}"
  fi

  # Belt-and-suspenders: help dlopen find material + Qt libs even if RPATH is wrong.
  mkdir -p "${APPDIR}/apprun-hooks"
  cat >"${APPDIR}/apprun-hooks/80-arachnel-libs.sh" <<'EOF'
# Ensure bundled Qcm.Material resolves when the QML plugin is dlopened.
# When sourced from AppRun, $0 is AppRun → AppDir root.
HERE="$(dirname "$(readlink -f "$0")")"
export LD_LIBRARY_PATH="$HERE/usr/lib:$HERE/usr/bin/qml_modules/Qcm/Material${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QML2_IMPORT_PATH="$HERE/usr/qml:$HERE/usr/bin/qml_modules${QML2_IMPORT_PATH:+:$QML2_IMPORT_PATH}"
EOF

  cat >"${bin_dir}/qt.conf" <<'EOF'
[Paths]
Prefix = ..
Plugins = plugins
# Qt built-in modules (QtQuick, Layouts, Shapes, …) live in usr/qml.
# App QML modules (Qcm.Material) are loaded via engine.addImportPath(…/qml_modules).
Qml2Imports = qml
Imports = qml
EOF
}

ensure_apprun_not_sed_patched() {
  local apprun="${APPDIR}/AppRun"
  [[ -f "${apprun}" ]] || return 0

  # If someone (or an old CI step) corrupted an ELF AppRun with a text insert,
  # refuse to package it.
  if file "${apprun}" | grep -q 'ELF'; then
    if grep -aq 'QT_QPA_PLATFORM' "${apprun}" 2>/dev/null; then
      echo "ERROR: AppRun ELF looks sed-patched (contains QT_QPA_PLATFORM text)." >&2
      echo "Use apprun-hooks instead of sed -i on AppRun." >&2
      exit 1
    fi
  fi
}

echo "==> Install AppRun hooks"
install_apprun_hooks

# Never bundle these system libraries. linuxdeploy copies them from the build
# machine (e.g. a Fedora distrobox) and those copies can be incompatible with
# the host distro the AppImage runs on - observed crashes at dlopen time for
# container-built libxcb-*, libxkbcommon and libmpg123 on a Bazzite host. The
# host always provides its own consistent X11/audio/TLS/glib stack, so exclude
# them and let them resolve at runtime. ICU is the exception: Qt 6.11.1 links
# ICU 73, which hosts do not ship, so it must stay bundled.
EXCLUDE_LIBS=(
  libX* libxcb* libxkbcommon* libxshmfence* libICE* libSM*
  libmpg123* libmp3lame* libFLAC* libsndfile* libvorbis* libogg* libopus*
  libasyncns* libpulse*
  libglib-2.0* libgio-2.0* libgmodule-2.0* libgobject-2.0* libgthread-2.0*
  libffi* libpcre2-8* libselinux* libmount* libblkid* libsystemd* libcap*
  libdbus-1* libssl* libcrypto* libgnutls* libnettle* libhogweed* libp11-kit*
  libtasn1* libidn2* libunistring* libkrb5* libk5crypto* libgssapi_krb5* libkeyutils*
  libzstd* liblzma* libbz2* libpng16* libgraphite2* libbrotli*
)
EXCLUDE_ARGS=()
for pat in "${EXCLUDE_LIBS[@]}"; do
  EXCLUDE_ARGS+=(--exclude-library="${pat}")
done

echo "==> linuxdeploy (Qt plugin)"
cd "${ROOT}"
# Explicit --plugin path; do not leave LINUXDEPLOY_PLUGIN_QT exported for the
# second pass - it would re-run qt deploy and may pick the wrong qmake.
"${LINUXDEPLOY}" --appdir "${APPDIR}" \
  --plugin qt \
  --executable "${APPDIR}/usr/bin/arachnel_app" \
  --desktop-file "${APPDIR}/arachnel.desktop" \
  --icon-file "${APPDIR}/arachnel.png" \
  "${EXCLUDE_ARGS[@]}"

echo "==> Deploy Qt FFmpeg multimedia backend"
QT_PLUGIN_DIR="$("${QMAKE}" -query QT_INSTALL_PLUGINS)"
MEDIA_PLUGIN="${QT_PLUGIN_DIR}/multimedia/libffmpegmediaplugin.so"
if [[ ! -f "${MEDIA_PLUGIN}" ]]; then
  echo "ERROR: Qt FFmpeg backend not found at ${MEDIA_PLUGIN}" >&2
  exit 1
fi
mkdir -p "${APPDIR}/usr/plugins/multimedia"
cp -L "${MEDIA_PLUGIN}" "${APPDIR}/usr/plugins/multimedia/"
"${LINUXDEPLOY}" --appdir "${APPDIR}" \
  --deploy-deps-only "${APPDIR}/usr/plugins/multimedia/libffmpegmediaplugin.so" \
  "${EXCLUDE_ARGS[@]}"

deploy_qml_modules
ensure_apprun_not_sed_patched

# Do not ship OpenSSL inside the AppImage. linuxdeploy pulls an OPENSSL_3.0.x
# copy onto LD_LIBRARY_PATH; rolling hosts (Arch/CachyOS) then fail to dlopen
# plugins that link host libcurl (needs OPENSSL_3.2+). Qt Network uses the
# system libssl.so.3 instead (present on Ubuntu 22.04+ / Fedora / Arch).
echo "==> Prefer system OpenSSL over AppImage copy"
mkdir -p "${APPDIR}/usr/lib/.bundled-ssl-unused"
for f in libssl.so.3 libcrypto.so.3 libssl.so libcrypto.so; do
  if [[ -e "${APPDIR}/usr/lib/${f}" ]]; then
    mv -f "${APPDIR}/usr/lib/${f}" "${APPDIR}/usr/lib/.bundled-ssl-unused/${f}"
  fi
done

# linuxdeploy-plugin-qt ignores --exclude-library, so the --plugin qt pass above
# still copies the container-built system libs into usr/lib. Remove them now
# (the host provides its own consistent set). The second pass below DOES respect
# --exclude-library, so it will not re-add them.
echo "==> Remove container-built system libs (host provides its own)"
cd "${APPDIR}/usr/lib"
for pat in "${EXCLUDE_LIBS[@]}"; do
  for f in ${pat}; do
    if [[ -e "${f}" || -L "${f}" ]]; then
      rm -f "${f}"
    fi
  done
done
cd "${ROOT}"

# Keep the host's core XCB and GL dispatch libraries and ship only the small
# extensions and FFmpeg dependencies that may be absent from a desktop.
echo "==> Bundle desktop and multimedia dependencies"
for soname in libxcb-xinput.so.0 libxcb-icccm.so.4 libxcb-keysyms.so.1 libOpenGL.so.0; do
  source_lib="$(ldconfig -p | awk -v name="${soname}" '$1 == name && !found { print $NF; found=1 }')"
  if [[ -z "${source_lib}" || ! -f "${source_lib}" ]]; then
    echo "ERROR: ${soname} is required for the AppImage" >&2
    exit 1
  fi
  cp -L "${source_lib}" "${APPDIR}/usr/lib/${soname}"
  if [[ ! -s "${APPDIR}/usr/lib/${soname}" ]]; then
    echo "ERROR: ${soname} missing from AppDir" >&2
    exit 1
  fi
done

# Keep optional XCB utilities outside the ordinary loader path. Arachnel
# loads them only when their host equivalents are missing; core XCB stays on
# the host, and launched games do not inherit an extra library search path.
bash "${ROOT}/scripts/ci/deploy-xcb-fallback.sh" "${APPDIR}"

# Distro FFmpeg builds can need these libraries; Qt SDK builds may not.
media_deps="$(LD_LIBRARY_PATH="${APPDIR}/usr/lib:${QT_LIB_DIR}" ldd "${APPDIR}/usr/plugins/multimedia/libffmpegmediaplugin.so")"
for soname in libxml2.so.2 libgsm.so.1; do
  source_lib="$(awk -v name="${soname}" '$1 == name { print $3; exit }' <<<"${media_deps}")"
  [[ -n "${source_lib}" ]] || continue
  if [[ ! -f "${source_lib}" ]]; then
    echo "ERROR: multimedia backend requires ${soname}, but it was not found" >&2
    exit 1
  fi
  if [[ ! -s "${APPDIR}/usr/lib/${soname}" ]]; then
    cp -L "${source_lib}" "${APPDIR}/usr/lib/${soname}"
  fi
done
if [[ ! -s "${APPDIR}/usr/plugins/platforms/libqxcb.so" ]]; then
  echo "ERROR: Qt xcb platform plugin missing from AppDir" >&2
  exit 1
fi

if [[ ! -s "${APPDIR}/usr/plugins/multimedia/libffmpegmediaplugin.so" ]]; then
  echo "ERROR: Qt FFmpeg backend missing from AppDir" >&2
  exit 1
fi

echo "==> AppImage"
# linuxdeploy writes the AppImage to the CWD (project root); remove any stale
# AppImage first so the find below picks the one just produced and never an
# older build from a previous run.
rm -f "${DIST}"/*.AppImage "${ROOT}"/*.AppImage 2>/dev/null || true
# Package only - Qt libs/QML already deployed above. Pass the excludes again:
# the second pass re-deploys the executable's dependency closure, which would
# otherwise pull the system libs (e.g. libmpg123 via Qt Multimedia) right back
# in after the OpenSSL move above.
env -u LINUXDEPLOY_PLUGIN_QT \
  "${LINUXDEPLOY}" --appdir "${APPDIR}" --output appimage \
  "${EXCLUDE_ARGS[@]}"

APPIMAGE="$(find "${DIST}" -maxdepth 1 -name '*.AppImage' -type f | head -n1)"
if [[ -z "${APPIMAGE}" ]]; then
  APPIMAGE="$(find "${ROOT}" -maxdepth 1 -name '*.AppImage' -type f | head -n1)"
fi
if [[ -z "${APPIMAGE}" ]]; then
  echo "AppImage was not produced" >&2
  exit 1
fi

OUT="${DIST}/Arachnel-${VERSION}-x86_64.AppImage"
mv -f "${APPIMAGE}" "${OUT}"
chmod +x "${OUT}"

echo "==> Done: ${OUT}"
