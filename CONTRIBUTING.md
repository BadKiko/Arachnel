# Contributing

PRs and issues welcome. Keep changes focused. If you're changing core layout / services, skim [docs/CONTRIBUTING.md](docs/CONTRIBUTING.md).

UI strings: English in code (`qsTr` / `translate`), Russian in `translations/arachnel_ru.ts`. Translations also go through [Weblate](https://hosted.weblate.org/engage/arachnel/).

**You don't need to install Boost.** CMake pulls Boost headers + libtorrent on first configure when there's no system libtorrent. If you *do* have system `libtorrent`, install Boost headers too or the build dies late on `#include <boost/...>`.

<details>
<summary><strong>Build on Windows</strong></summary>

1. Git + LFS (fonts in QmlMaterial):

```powershell
winget install --id Git.Git -e
winget install --id GitHub.GitLFS -e
git lfs install
```

2. [Qt Online Installer](https://www.qt.io/download-qt-installer) - pick **Qt 6.8+** (CI uses 6.11). Under the kit tick:
   - **MinGW 64-bit** (easiest with `run.ps1`)
   - **Qt Multimedia**
   - **Qt Shader Tools**
   - under Tools: **MinGW**, **CMake**, **Ninja**

3. Clone and run:

```powershell
git clone https://github.com/BadKiko/Arachnel.git
cd Arachnel
.\run.ps1
```

First configure can take a while (libtorrent / QmlMaterial / Boost download). If Qt isn't found, set `QT_INSTALL_DIR` to your Qt root (the folder that contains `6.x.y` and `Tools`).

</details>

<details>
<summary><strong>Build on Linux</strong></summary>

Need a C++20 compiler, CMake 3.20+, Ninja (or Make), Git, **git-lfs**, and **Qt 6.8+** with Multimedia + Shader Tools.

**Arch / CachyOS**

```bash
sudo pacman -S --needed base-devel cmake ninja git git-lfs \
  qt6-base qt6-declarative qt6-multimedia qt6-shadertools qt6-tools
git lfs install
git clone https://github.com/BadKiko/Arachnel.git
cd Arachnel
./run.sh
```

**Ubuntu / Debian** - distro Qt is often too old. Easiest: install Qt 6.8+ via the [Online Installer](https://www.qt.io/download-qt-installer) (same modules as Windows: Multimedia, Shader Tools), then:

```bash
sudo apt install build-essential cmake ninja-build git git-lfs
git lfs install
export CMAKE_PREFIX_PATH=/path/to/Qt/6.x.y/gcc_64
./run.sh
```

Skip system `libtorrent` unless you also have Boost headers. Otherwise let CMake fetch it.

</details>

<details>
<summary><strong>Optional trailer remux</strong></summary>

`run.ps1` and `scripts/ci/package-appimage.sh` accept
`ARACHNEL_ENABLE_TRAILER_REMUX=ON` or `OFF` (default `OFF`). An unset value
also selects `OFF` on the next configure. No FFmpeg development files are
needed when it is off.

On Windows, `ON` requires `ARACHNEL_FFMPEG_INCLUDE_DIR` for public FFmpeg
headers, `ARACHNEL_FFMPEG_CONFIG_INCLUDE_DIR` for the generated
`libavutil/avconfig.h`, and `ARACHNEL_AVFORMAT_LIBRARY`,
`ARACHNEL_AVCODEC_LIBRARY`, `ARACHNEL_AVUTIL_LIBRARY` for matching import
libraries. On Linux, `ON` uses `pkg-config` for `libavformat`, `libavcodec`,
and `libavutil`; the supported major sets are 60/60/58 and 61/61/59. Headers,
libraries and deployed runtime versions must match. See the CMake module for
the exact runtime version check.

For example, after setting the five Windows SDK variables listed above:

```powershell
$env:ARACHNEL_ENABLE_TRAILER_REMUX = 'ON'
.\run.ps1 --package
```

On Linux, point `PKG_CONFIG_PATH` (or `PKG_CONFIG` for the executable) at the
matching development packages if necessary, then use:

```bash
ARACHNEL_ENABLE_TRAILER_REMUX=ON bash scripts/ci/package-appimage.sh
```

The option only controls building the integration. A shippable package still
needs compatible FFmpeg runtime dependencies, component notices, artifact
verification, and CI coverage; it is not enabled by default in CI. Isolated
argument and cache checks are `tests/test_remux_run_args.ps1` (Windows, set
`CMAKE_PREFIX_PATH` to a Qt MinGW kit) and
`bash tests/test_remux_package_args.sh` (Linux). These use temporary stub
projects and intentionally stop before building or packaging the app.

</details>
