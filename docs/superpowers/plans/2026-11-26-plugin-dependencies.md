# Plugin dependencies: release manifest and install copy — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Every built plugin loads from a fresh install, in development and in release builds, from one vcpkg root (#43, #45).

**Architecture:** Cork becomes a vcpkg overlay port built with GMP, so one vcpkg root holds every library. A CMake install step copies the DLLs that the app and the plugins load. A tracked `vcpkg.json` and preset give release builds the same libraries through the vcpkg toolchain.

**Tech Stack:** CMake (`file(GET_RUNTIME_DEPENDENCIES)`, presets v3+), vcpkg (manifest mode, overlay ports, baseline `e6d62cc9ce8f8d9687df14521118f2ec3c10ee6a`), MSVC 2022 x64.

**Spec:** `docs/superpowers/specs/2026-11-26-plugin-dependencies-design.md`

## Global Constraints
- Branch `plugins-working` in worktree `M:\CLionProjects\CloudCompare\.claude\worktrees\mesh-vbo-cache`. Commit only named paths with the session trailer; message names the ticket. Never `git add -A`, never `--no-verify`.
- No plugin source change except build files (`CMakeLists.txt`, `*.cmake`) and Cork port patches.
- Qt stays `M:/Qt/6.11.2/msvc2022_64`; Qt DLLs are copied by `cmake/DeployQt.cmake`, not by the new step.
- Not built: qPDAL, qLAS_FWF, qMasonry (deprecated), qFBX (Autodesk), qSTEP (#35, later task).
- Dependencies only in `M:\cloudcompare_deps` (owner approval) and the release build folder.
- Long vcpkg builds run at low priority: `start "" /low /wait /b <cmd>` inside the env wrapper.
- Commands: `cmd //c "M:\claude-tmp\env.bat <command>"` (MSVC x64; cds to the worktree).
- Development build: preset `win-release-app` (untracked `CMakeUserPresets.json`), build dir `build/app`, install `build/app-install`.
- Before an install into `build/app-install`: check that no `CloudCompare.exe` runs from it; never kill one.
- Models: Opus for CMake and port code; Sonnet for installs, builds and checks.

## Review Focus
1. A DLL that two plugins load is copied once and not reported missing (Task 2 test).
2. A plugin DLL that loads a DLL from another plugin folder or from the exe folder is not reported missing (Task 2 test).
3. A system DLL under `C:\Windows` is never copied (Task 2 test).
4. A development install run twice copies nothing new the second time and reports nothing (Task 2 test).
5. A release configure with a feature off does not build that feature's libraries (Task 3 check).

## Controller step before Task 1
- `vcpkg list` in `M:\cloudcompare_deps\vcpkg` and in `M:\cloudcompare_deps\vcpkg_cgal`: save both lists to `.superpowers/vcpkg-before.txt` (the rollback record).

---

### Task 1: One vcpkg root, Cork as an overlay port built with GMP

**Files:**
- Create (outside the repo): `M:\cloudcompare_deps\ports\cork\vcpkg.json`, `portfile.cmake`, `CMakeLists.txt`, `0001-topocache-mesh.patch`, `0002-drop-debug-print.patch`, `0003-use-gmp-on-windows.patch`
- Modify: `plugins/core/Standard/qCork/cmake/CorkSupport.cmake`
- Modify (untracked): `CMakeUserPresets.json` preset `win-release-app` only

**Interfaces:**
- Produces: vcpkg port `cork` (installs `include/cork.h`, `lib/cork.lib`), depends on vcpkg `gmp`.
- Produces: `CorkSupport.cmake` accepts `GMP_INCLUDE_DIR`, `GMP_RELEASE_LIBRARY_FILE`, `GMPXX_RELEASE_LIBRARY_FILE` as an alternative to the `MPIR_*` pair (either pair is enough; GMP wins when both are set).
- Produces: `win-release-app` with one vcpkg path, `M:/cloudcompare_deps/vcpkg/installed/x64-windows`, and Cork/GMP/libigl variables pointing into it.

- [ ] **Step 1: Check gmpxx.** In `M:\cloudcompare_deps\vcpkg_cgal\x64-windows` (it has `gmp`): `include/gmpxx.h` and a `gmpxx` lib exist. If either is missing, stop: report BLOCKED.
- [ ] **Step 2: Write the port.** Source `vcpkg_from_github(REPO CloudCompare/cork REF a09d474b...)` with its SHA512 (full commit hash from `git -C M:\cloudcompare_deps\cork rev-parse HEAD`). Patches: the 2 edits now in the clone (`git -C M:\cloudcompare_deps\cork diff`), plus `0003` that makes `src/isct/gmpext4.h` and `fixint.h` include `gmpxx.h`/`gmp.h` on `_WIN32`. Build file: the clone's `CMakeLists.txt` with `NO_TIMER`, linking `gmp` and `gmpxx`.
- [ ] **Step 3: Rebuild the root.** In `M:\cloudcompare_deps\vcpkg`: `vcpkg remove mpir`, then `vcpkg install gmp mpfr cgal libigl[cgal] cork --overlay-ports=M:\cloudcompare_deps\ports` (low priority). Expected: all installed; `vcpkg list` shows no `mpir`.
- [ ] **Step 4: CorkSupport.cmake GMP path** with the interface above; MPIR path unchanged.
- [ ] **Step 5: Preset.** `win-release-app`: drop the `vcpkg_cgal` prefix path; set `CORK_*` to the root's include and `cork.lib`, `GMP_*`/`GMPXX_*` to the root, `LIBIGL_INCLUDE_DIR` to the root include, and remove `MPIR_*`.
- [ ] **Step 6: Verify.** `cmake --preset win-release-app`, `cmake --build build/app --target QCORK_PLUGIN QMESH_BOOLEAN_PLUGIN`. Expected: both link. Then the full app build of `build/app` succeeds.
- [ ] **Step 7: Commit** `build: qCork links Cork from a vcpkg overlay port with GMP (#45)` with `plugins/core/Standard/qCork/cmake/CorkSupport.cmake`. Copy the port folder listing and `vcpkg list` into the report.

### Task 2: Development install copies runtime DLLs

**Files:**
- Modify: `cmake/Install.cmake` (new function)
- Modify: `qCC/CMakeLists.txt` (call it for the CloudCompare install folder; the same for `ccViewer/CMakeLists.txt` when it is built)
- Modify: root `CMakeLists.txt` (cache variable `CC_RUNTIME_DLL_DIRS`)
- Create: `cmake/tests/RuntimeDllCopyTest.cmake` (script-mode test of the filter and the report)
- Modify (untracked): `CMakeUserPresets.json` `win-release-app`: `CC_RUNTIME_DLL_DIRS = M:/cloudcompare_deps/vcpkg/installed/x64-windows/bin`

**Interfaces:**
- Produces: `function(InstallRuntimeDlls)` with `DEST_FOLDER <dir>`; installs an `install(CODE)` block that runs at install time.
  - Inputs: `<DEST_FOLDER>/CloudCompare.exe` (or `ccViewer.exe`) and every `*.dll` in `<DEST_FOLDER>/plugins`.
  - `file(GET_RUNTIME_DEPENDENCIES ... DIRECTORIES ${CC_RUNTIME_DLL_DIRS} <DEST_FOLDER> <DEST_FOLDER>/plugins PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-" "^Qt6" POST_EXCLUDE_REGEXES "[/\\\\][Ww][Ii][Nn][Dd][Oo][Ww][Ss][/\\\\]")`.
  - Copies each resolved DLL that is not already in `<DEST_FOLDER>` or `<DEST_FOLDER>/plugins` into `<DEST_FOLDER>`.
  - Prints `missing runtime DLL: <name> (needed by <file>)` for each unresolved name; prints `runtime DLLs copied: <N>` once.
  - `CC_RUNTIME_DLL_DIRS` empty or not WIN32: the function adds nothing.
- The filter and the report are a separate function in `cmake/Install.cmake` that `RuntimeDllCopyTest.cmake` calls in script mode on fixed lists.

- [ ] **Step 1: Write the failing test** `cmake/tests/RuntimeDllCopyTest.cmake` (`cmake -P`): with resolved list `{a.dll in deps, a.dll again, plugins/b.dll, C:/Windows/System32/c.dll}` and unresolved `{d.dll}`, the helper returns copy list `{a.dll}` and report lines exactly `missing runtime DLL: d.dll (needed by x.dll)` and `runtime DLLs copied: 1`. Register it with `add_test(NAME RuntimeDllCopy COMMAND ${CMAKE_COMMAND} -P ...)` under `BUILD_TESTING`.
- [ ] **Step 2: Run** `cmake -P cmake/tests/RuntimeDllCopyTest.cmake`. Expected: fails (function not defined).
- [ ] **Step 3: Implement** the helper and `InstallRuntimeDlls`; call it from `qCC/CMakeLists.txt` after the plugin install.
- [ ] **Step 4: Run** the test again. Expected: pass.
- [ ] **Step 5: Real install check.** Rename `build/app-install` to `build/app-install-old` (do not delete), `cmake --preset win-release-app`, `cmake --build build/app`, `cmake --install build/app`. Expected: no `missing runtime DLL` line; every plugin DLL loads with the `WinDLL` check (python ctypes, install dir on `PATH` only); a second `cmake --install` prints `runtime DLLs copied: 0`. Then delete `build/app-install-old`.
- [ ] **Step 6: Commit** `build: install the DLLs that the app and its plugins load (#43)` with the tracked paths.

### Task 3: Release manifest and preset

**Files:**
- Create: `vcpkg.json` (repo root)
- Create: `CMakePresets.json` (repo root) with `win-release-vcpkg`
- Modify: `.gitignore` only if `vcpkg_installed/` needs an entry

**Interfaces:**
- `vcpkg.json`: `name` `cloudcompare`, `builtin-baseline` `e6d62cc9ce8f8d9687df14521118f2ec3c10ee6a`, no default dependencies beyond what the core build needs (read the root and `libs/` CMake; Qt excluded), one feature per plugin group: `draco`, `e57`, `las`, `pcl`, `opencv`, `cork` (overlay), `mesh-boolean`, plus any other the plugin CMake files need (list them in the report with the plugin each serves).
- `win-release-vcpkg`: generator Ninja, `binaryDir` `build/release-vcpkg`, `CMAKE_TOOLCHAIN_FILE` `$env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake`, `VCPKG_OVERLAY_PORTS` `$env{CC_VCPKG_OVERLAY_PORTS}`, `VCPKG_MANIFEST_FEATURES` all features, `X_VCPKG_APPLOCAL_DEPS_INSTALL` ON, `CC_RUNTIME_DLL_DIRS` `${sourceDir}/build/release-vcpkg/vcpkg_installed/x64-windows/bin`, `CMAKE_PREFIX_PATH` Qt, the plugin options ON as in `win-release-app` (no qSTEP, no deprecated, no FBX), and the plugin variables derived from `${sourceDir}/build/release-vcpkg/vcpkg_installed/x64-windows`.

- [ ] **Step 1:** Write `vcpkg.json` and the preset.
- [ ] **Step 2: Configure** with `VCPKG_ROOT=M:\cloudcompare_deps\vcpkg`, `CC_VCPKG_OVERLAY_PORTS=M:\cloudcompare_deps\ports` (low priority; vcpkg binary cache reuses the Task 1 builds). Expected: configure succeeds; list the plugins configured ON.
- [ ] **Step 3: Feature check.** Configure once more into `build/release-vcpkg-nopcl` with `VCPKG_MANIFEST_FEATURES` without `pcl`. Expected: the vcpkg step installs no `pcl`. Delete that folder after.
- [ ] **Step 4: Build and install** into `build/release-vcpkg-install`. Expected: no `missing runtime DLL` line; every plugin DLL loads (`WinDLL` check).
- [ ] **Step 5: Commit** `build: vcpkg manifest and release preset for the plugin libraries (#43)` with `vcpkg.json`, `CMakePresets.json` (and `.gitignore` if changed).

### Controller step after Task 3
- Owner opens `build\app-install\CloudCompare\CloudCompare.exe` and sees the plugin list.
- #43 and #45 close after that, with the owner's word.

## Glossary
- root: one vcpkg folder with its `installed/x64-windows` tree.
- overlay port: a vcpkg recipe in `M:\cloudcompare_deps\ports`, used before vcpkg's own.
- applocal: vcpkg's copy of DLLs next to an installed target.
- `WinDLL` check: python `ctypes.WinDLL(path)` on each plugin DLL; a load error names the DLL.
