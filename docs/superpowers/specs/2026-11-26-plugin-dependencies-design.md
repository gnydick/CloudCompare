# Plugin dependencies: release manifest and install copy — design (#43, #45)

## Intent
- Owner goal (2026-11-26): "let's get all of the plugins working"; then "start getting all of the plugins working".
- Tickets: #43 "App install does not copy the third-party DLLs that plugins need"; #45 "qCork builds only from a locally patched Cork clone outside the repo".
- Owner rulings (2026-11-26):
  - "2 toolchains. development uses m:\cloudcompare_deps and release builds use vcpkg".
  - Release: "vcpkg.json in repo". Development install: "yes copy them".
  - Cork: "b" — a vcpkg overlay port in `M:\cloudcompare_deps`.
  - Do not build deprecated plugins (qPDAL, qLAS_FWF, qMasonry). Skip qFBX (Autodesk).

## Today
- The development preset `win-release-app` (untracked `CMakeUserPresets.json`) finds libraries with `CMAKE_PREFIX_PATH`: Qt, `M:/cloudcompare_deps/vcpkg/installed/x64-windows`, `M:/cloudcompare_deps/vcpkg_cgal/x64-windows`.
- It does not use the vcpkg toolchain.
- Two vcpkg roots exist because vcpkg `gmp` refuses to build next to `mpir`; qCork asked for MPIR, qMeshBoolean (libigl[cgal]) needs gmp.
- `cmake --install` copies plugin DLLs, and only qLAS (LASzip) and q3DMASC (OpenCV world) copy a third-party DLL (`copy_files`). 85 DLLs were hand-copied.
- Cork (`M:\cloudcompare_deps\cork`, CloudCompare/cork a09d474b) has an untracked `CMakeLists.txt`, `NO_TIMER`, and 2 source edits.
- Cork selects GMP or MPIR by preprocessor (`src/isct/gmpext4.h`, `fixint.h`: `mpirxx.h`/`mpir.h` or `gmpxx.h`/`gmp.h`).
- vcpkg baseline in use: `e6d62cc9ce8f8d9687df14521118f2ec3c10ee6a`.

## Goals
1. A release build configures with the vcpkg toolchain in manifest mode from a tracked `vcpkg.json`, and its install has every DLL the built plugins load.
2. A development install copies every non-system, non-Qt DLL that the app and the plugins load, from configured folders.
3. One vcpkg root serves all plugins: Cork builds against GMP.
4. Cork is a vcpkg overlay port in `M:\cloudcompare_deps`; its patches are files of the port.
5. A missing DLL is named in the install output.

## Non-goals
- No change to the plugins' source, except build files.
- qSTEP (#35) stays OFF in this work; its port is a separate task.
- No Qt from vcpkg: Qt stays `M:/Qt/6.11.2/msvc2022_64` and its existing deploy step.
- No CI setup.

## Anti-goals
- A development build that starts to rebuild vcpkg libraries.
- A release install that silently lacks a DLL.

## Approaches (development copy)
- A (chosen, controller recommendation; owner chose "copy them"): at install, CMake lists the DLLs that the exe and the plugin DLLs load (`file(GET_RUNTIME_DEPENDENCIES)`), and copies those found in the folders of a cache variable.
- B (rejected for development): the vcpkg toolchain in development. The owner keeps development on `M:\cloudcompare_deps`.
- C (rejected): a hand list per plugin; it goes out of date without warning.

## Decisions
### Release manifest
- Tracked `cmake/vcpkg/vcpkg.json`, `builtin-baseline` `e6d62cc9ce8f8d9687df14521118f2ec3c10ee6a`. (designer's call)
  - Not at the repo root (review ruling 2026-11-26): the vcpkg toolchain switches to manifest mode when `vcpkg.json` is in the source root. Every build that passes the vcpkg toolchain would then install from this manifest.
  - The release preset sets `VCPKG_MANIFEST_DIR` to `${sourceDir}/cmake/vcpkg`. `VCPKG_INSTALLED_DIR` stays `build/release-vcpkg/vcpkg_installed`, set by the preset.
- One vcpkg feature per plugin group, so a release can turn a plugin off without building its libraries. (designer's call)
  - Feature names follow the plugin: `draco`, `e57` (xerces-c), `las` (laszip), `pcl` (pcl), `opencv` (opencv4[world]: q3DMASC), `cork` (cork overlay port, gmp), `mesh-boolean` (libigl[cgal]), `eigen` (eigen3 for plugins that need it).
  - The exact port list per plugin is read from each plugin's `CMakeLists.txt` by the builder and listed in the plan.
- A tracked preset `win-release-vcpkg` in a new tracked `CMakePresets.json` (none exists today; the developer presets stay in the untracked `CMakeUserPresets.json`): `CMAKE_TOOLCHAIN_FILE` from `$env{CC_VCPKG_ROOT}`, `VCPKG_MANIFEST_FEATURES` for the plugins it turns on, `VCPKG_OVERLAY_PORTS` from `$env{CC_VCPKG_OVERLAY_PORTS}`, Qt from `$env{CC_QT_DIR}`. (designer's call)
  - `CC_VCPKG_ROOT`, not `VCPKG_ROOT`: `vcvars64.bat` sets `VCPKG_ROOT` to Visual Studio's own vcpkg (measured 2026-11-26).
  - `LIBIGL_RELEASE_LIBRARY_FILE` is `gmp.lib`: libigl is header-only, and qMeshBoolean's build file requires a library file (placeholder, as in development).
- Release install copies DLLs with the same install copy step as development; vcpkg's applocal install is OFF.
  - Owner decision 2026-11-26 ("Our copy only"): applocal put 8 plugins' DLLs into `plugins/`, and Qt's `LoadLibrary` of a plugin does not search `plugins/` for its dependencies (measured: 8 plugins failed to load the Qt way).
- Variables that plugins need and the vcpkg config does not give (`DRACO_LIBRARIES`, `LASZIP_*`, `CORK_*`, `LIBIGL_*`, `OpenCV_WORLD_DLL`, `EIGEN_ROOT_DIR`): the release preset derives them from `${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}`.

### Development install copy
- New cache variable `CC_RUNTIME_DLL_DIRS` (list of folders). Empty: the copy step does nothing. (designer's call)
- New function in `cmake/Install.cmake`, called once for the CloudCompare install folder (and ccViewer when built).
- It runs `file(GET_RUNTIME_DEPENDENCIES)` at install time on `CloudCompare.exe` and every installed plugin DLL, with `DIRECTORIES ${CC_RUNTIME_DLL_DIRS}`.
- It excludes Windows system DLLs (`api-ms-*`, `ext-ms-*`, files under `%SystemRoot%`) and Qt DLLs (copied by `DeployQt.cmake`).
- It copies each resolved DLL next to the exe.
- A dependency DLL found only in `plugins/` does not count as found: the loader searches the exe folder, not the plugin's folder (owner decision 2026-11-26). `plugins/` is scanned for plugin DLLs, not searched for their dependencies.
- The load check loads each plugin DLL the way Qt does (plain `LoadLibrary` of the full path, exe folder as the application folder), not with Python's default search. It prints one line per unresolved DLL: `missing runtime DLL: <name> (needed by <file>)`.
- Windows only; other platforms keep today's install.
- The development preset sets `CC_RUNTIME_DLL_DIRS` to the `bin` folder of the single vcpkg root.

### One vcpkg root
- Cork builds with GMP (`gmpxx.h`, `gmp.h`); `mpir` is removed from the development root after the switch. (designer's call)
- `CorkSupport.cmake` gets GMP variables next to the MPIR ones; MPIR stays accepted for other users.
- The second root `vcpkg_cgal` is merged into the first: `libigl[cgal]`, `cgal`, `gmp`, `mpfr` installed in `M:\cloudcompare_deps\vcpkg`.
- Not checked: that vcpkg `gmp` installs `gmpxx`. The plan's first step checks it; if it does not, stop and report.

### Cork overlay port
- Port folder `M:\cloudcompare_deps\ports\cork`: `vcpkg.json`, `portfile.cmake`, the `CMakeLists.txt` now in the clone, and 2 patch files for the 2 edits, plus `NO_TIMER`.
- Source: `CloudCompare/cork` at `a09d474b`, fetched by `vcpkg_from_github` with its SHA512.
- The development root installs it with `--overlay-ports=M:\cloudcompare_deps\ports`.
- The overlay folder is outside the repo (owner ruling B). The release preset reads its path from `CC_VCPKG_OVERLAY_PORTS`.

## Tests
- Development: delete `build/app-install`, run `cmake --install build/app`; the output has no `missing runtime DLL` line; every plugin DLL loads (`WinDLL` check); the app starts and lists the plugins.
- Release: configure `win-release-vcpkg` with all features into a new build folder; build; install into an empty folder; same checks.
- Cork: a clean `vcpkg install cork --overlay-ports=...` then a qCork rebuild; the qCork DLL loads.
- Each plugin check inside the app is a separate task (owner scope "Check each in the app").

## Left to the builder
- The block of the copy function and its file names.
- The order of features in `vcpkg.json`.

## Glossary
- toolchain: `CMAKE_TOOLCHAIN_FILE` of vcpkg; it makes `find_package` read the manifest's libraries.
- manifest mode: vcpkg installs the libraries listed in `vcpkg.json` into the build folder.
- overlay port: a vcpkg recipe kept outside the vcpkg tree; vcpkg uses it before its own.
- applocal: vcpkg's copy of a target's DLLs next to it.
- runtime dependency: a DLL that an exe or a DLL loads at start.
