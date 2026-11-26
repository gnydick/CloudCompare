# Mesh GPU cache: scalar fields with hidden values — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A mesh whose only fallback reason is a shown SF with hidden values draws on the cached path, with the `glBegin` picture (#11).

**Architecture:** The index cache keeps a CPU list of kept triangles per (triangles, sub-mesh, SF, color scale) stamps. Four new index kinds hold the kept triangles as GL index buffers. The draw selects them when the flag `filterHiddenSF` is set.

**Tech Stack:** C++17, Qt 6 (`QOpenGLFunctions_2_1`, QTest), OpenMP through `ccParallel`, CMake presets.

**Spec:** `docs/superpowers/specs/2026-11-26-mesh-cache-hidden-sf-design.md`; base spec `docs/superpowers/specs/2026-11-25-mesh-vbo-cache-design.md`.

## Global Constraints
- Branch `mesh-vbo-cache`. Commit only named paths: `git commit -m "<msg>" -- <paths>`. Never `git add -A`, never `--no-verify`.
- Each commit message names #11 and ends with the trailer lines of the session.
- No new external dependency.
- All GL calls on the thread of the current context. No VAO. GLSL `#version 120`.
- After each prepare and each draw, `GL_ARRAY_BUFFER` and `GL_ELEMENT_ARRAY_BUFFER` bindings are 0.
- `current()` of every stamp is read before any read of its source data.
- Parallel fills: `ccParallel` blocks, `Mode::Parallel`; workers never call GL and only read sources.
- Kept triangle: all 3 vertices have a non-null `ccScalarField::getValueColor`.
- The picture of the cached path equals the `glBegin` path in every pixel and channel.
- `fallBackDisplay` keeps its meaning for evaluation B and the per-frame shader path.
- Models: Opus for code; Sonnet for builds, test runs and measurements.
- Commands run from a shell with the MSVC x64 environment loaded (`cmd //c "M:\claude-tmp\env.bat <command>"`):
  - Build: `cmake --build --preset win-release --target <target>`
  - Test: `ctest --preset win-release -R <regex> --output-on-failure`, with `CC_TEST_REQUIRE_GL=1` for GL tests.

## Review Focus
1. Entity picking of a filtered mesh: no SF color attribute is bound; the pick color fills only kept triangles (test in Task 3).
2. A sub-mesh that shows the SF while its parent shows RGB, on one cloud (test in Task 3).
3. A switch of the displayed SF to one with no hidden values: the draw returns to the unfiltered kind with no rebuild of it (test in Task 3).
4. A mesh above `minLODTriangleCount` during camera motion: the filtered mesh draws in full, as other cached meshes (test in Task 3).
5. Every triangle hidden: the frame draws nothing and leaves the bindings at 0 (tests in Task 2 and Task 3).

## Controller step before Task 1 (not an implementer task)
- The working tree holds uncommitted timer edits (marker `CC_DIAG_DRAW_TIMING`) in 4 files, one of them `ccGenericMesh.cpp`.
- Save them: `git diff > .superpowers/diag-draw-timing.patch`. Then `git checkout -- libs/qCC_db/include/ccHObject.h libs/qCC_db/src/ccHObject.cpp libs/qCC_db/src/ccGenericMesh.cpp libs/qCC_glWindow/src/ccGLWindowInterface.cpp`.
- Check: `git status --short` lists no tracked file as modified.

---

### Task 1: Display flags `filterHiddenSF` and `cacheRefused`

**Files:**
- Modify: `libs/qCC_db/include/ccGenericMesh.h` (`DisplayFlags`, around `:420`–`:446`)
- Modify: `libs/qCC_db/src/ccGenericMesh.cpp` (`evaluateDisplayFlags`, `:260`–`:368`)
- Test: `libs/qCC_db/test/TestMeshDisplayFlags.cpp`

**Interfaces:**
- Produces: `bool DisplayFlags::filterHiddenSF` = `glParams.showSF && sfMayHaveHiddenValues`, read after the picking block (`:318` keeps `showSF` in picking for this case).
- Produces: `bool DisplayFlags::cacheRefused` = the `fallBackDisplay` expression without its `showSF && sfMayHaveHiddenValues` term.
- `fallBackDisplay` stays as today and is written as `cacheRefused || filterHiddenSF`.
- `prepareCachedDraw` still reads `fallBackDisplay` in this task (Task 3 switches it).

- [ ] **Step 1: Write the failing tests** in `TestMeshDisplayFlags`:
  - `hiddenSFSetsFilterOnly`: mesh with SF shown, `showNaNValuesInGrey(false)`, display start above min. Assert `filterHiddenSF == true`, `cacheRefused == false`, `fallBackDisplay == true`.
  - `hiddenSFInPickingSetsFilter`: same mesh, picking context. Assert `filterHiddenSF == true`, `glParams.showSF == true`.
  - `greySFSetsNoFilter`: same mesh with `showNaNValuesInGrey(true)`. Assert `filterHiddenSF == false`, `fallBackDisplay == false`.
  - `hiddenSFWithHiddenVerticesRefusesCache`: hidden SF plus a vertex visibility table. Assert `cacheRefused == true`.
- [ ] **Step 2: Run** `ctest --preset win-release -R TestMeshDisplayFlags --output-on-failure`. Expected: build fails (no member `filterHiddenSF`).
- [ ] **Step 3: Add the two members and compute them** in `evaluateDisplayFlags`.
- [ ] **Step 4: Run** the same command and the full `ctest --preset win-release` (with `CC_TEST_REQUIRE_GL=1`). Expected: all pass.
- [ ] **Step 5: Commit** `feat: split the mesh fallback test for hidden SF values (#11)` with the 3 paths.

### Task 2: Kept-triangle fills and the four SF index kinds

**Files:**
- Modify: `libs/qCC_db/include/ccMeshBufferFill.h`, `libs/qCC_db/src/ccMeshBufferFill.cpp`
- Modify: `libs/qCC_db/include/ccMeshGLCache.h`, `libs/qCC_db/src/ccMeshGLCache.cpp`
- Modify: `libs/qCC_db/include/ccGLBufferSlot.h`, `libs/qCC_db/src/ccGLBufferSlot.cpp` (only if a 0-entry buffer needs it)
- Test: `libs/qCC_db/test/TestMeshBufferFill.cpp`, `libs/qCC_db/test/TestMeshGLCache.cpp`

**Interfaces:**
- Consumes: none from Task 1.
- Produces, in `ccMeshBufferFill`:
  - `QCC_DB_LIB_API void KeptTriangles(const ccGenericMesh& mesh, const ccScalarField& sf, std::vector<unsigned>& kept, ccParallel::Mode mode);`
    - Writes the local triangle numbers of kept triangles in ascending order (`t` for a `ccMesh`, the local number for a `ccSubMesh`). May throw `std::bad_alloc`.
    - Two passes: one hidden bit per cloud vertex, then per-block kept counts, a prefix sum and a parallel write.
  - `QCC_DB_LIB_API void FillKeptTriangles(const ccGenericMesh& mesh, const std::vector<unsigned>& kept, Layout layout, unsigned* dst, ccParallel::Mode mode);`
    - 3 values per kept triangle. Indexed: the 3 cloud vertex numbers. Expanded: `3g`, `3g+1`, `3g+2`, with `g = t` for a `ccMesh` and `g = getTriGlobalIndex(local)` for a sub-mesh.
  - `QCC_DB_LIB_API void FillKeptWire(const ccGenericMesh& mesh, const std::vector<unsigned>& kept, Layout layout, unsigned* dst, ccParallel::Mode mode);`
    - 6 values per kept triangle, the edge order of `FillWire`.
- Produces, in `ccMeshBufferKind` after `WireExpanded`: `TrianglesIndexedSF`, `TrianglesExpandedSF`, `WireIndexedSF`, `WireExpandedSF`. `ccMeshIndexKindCount` becomes 8.
- Produces, in `ccMeshIndexCache`:
  - The SF kinds are prepared from a kept list that the cache stores with the stamps it was made for: triangles, sub-mesh, SF `changeStamp()`, color scale `changeStamp()` (pattern of `updateMaxIndexes`, `ccMeshGLCache.cpp:606`).
  - The SF and its scale are the cloud's `getCurrentDisplayedScalarField()` at prepare time; their stamps are read in `readSources`.
  - Plan of an SF kind: stamps `{triangles, subMesh, sf, scale}`, entry count `(wire ? 6 : 3) * kept.size()`.
  - A `ccMesh` owner accepts `TrianglesExpandedSF` (it still refuses `TrianglesExpanded`).
  - An SF kind with no displayed SF, or an SF shorter than the cloud, is `SourceCheckFailed` (use `CheckSources` with `NeedSF`).
  - `std::size_t keptTriangleCount()`: the size of the stored kept list (0 when none was made).
- A kept list of 0 triangles gives a slot that is fresh, `entryCount() == 0`, and holds no GL buffer; `prepare` returns `Ready`.

- [ ] **Step 1: Write the failing CPU tests** in `TestMeshBufferFill`:
  - `keptTrianglesSkipsHiddenVertex_data/…`: rows for NaN value, value below start, value above stop, grey on (nothing skipped), every vertex hidden (empty list). Assert `kept` equals the list from a serial reference loop over `getValueColor`.
  - `keptTrianglesParallelEqualsSerial`: grid above one block size; `Mode::Parallel` equals `Mode::Serial`.
  - `fillKeptTrianglesIndexedAndExpanded`, `fillKeptWire`: exact values for a 4-triangle mesh with triangle 1 hidden; a sub-mesh row with global numbers `{5, 2, 7}`.
- [ ] **Step 2: Write the failing GL tests** in `TestMeshGLCache`:
  - `sfKindsRebuildOnSFStampOnly`: prepare an SF kind; second prepare rebuilds nothing; `setMinDisplayed` then prepare rebuilds it once; color scale `update()` rebuilds it once.
  - `sfKindEntryCountFollowsKeptList`: entry count is `3 * keptTriangleCount()` (wire: 6×).
  - `meshAcceptsTrianglesExpandedSF`: a `ccMesh` prepare of `TrianglesExpandedSF` is `Ready`; of `TrianglesExpanded` stays `SourceCheckFailed`.
  - `allHiddenGivesEmptyReadySlot`: `Ready`, entry count 0, bindings 0 after prepare.
  - `sfKindWithoutDisplayedSFFailsCheck`: `SourceCheckFailed`, no rebuild.
- [ ] **Step 3: Run** `ctest --preset win-release -R "TestMeshBufferFill|TestMeshGLCache" --output-on-failure`. Expected: build fails on the missing names.
- [ ] **Step 4: Implement** the fills, the kinds, the kept list and the plans. Update the `static_assert` at `ccMeshGLCache.cpp:44` and every `switch` on `ccMeshBufferKind`.
- [ ] **Step 5: Run** the full suite with `CC_TEST_REQUIRE_GL=1`. Expected: all pass.
- [ ] **Step 6: Commit** `feat: kept-triangle index buffers for SF values that hide triangles (#11)` with the changed paths.

### Task 3: Draw filtered meshes on the cached path

**Files:**
- Modify: `libs/qCC_db/src/ccGenericMesh.cpp` (`DisplayProgramAttributes` `:433`, `prepareCachedDraw` `:488`–`:688`, the cached draw call near `:763`)
- Test: `libs/qCC_db/test/TestMeshCachedDraw.cpp`, `libs/qCC_db/test/TestSubMeshCachedDraw.cpp`, `libs/qCC_db/test/TestMeshCacheFreshness.cpp`, `libs/qCC_db/test/TestMeshDisplayFlags.cpp`, helpers in `MeshFixtures.h` if needed

**Interfaces:**
- Consumes: `DisplayFlags::filterHiddenSF`, `DisplayFlags::cacheRefused` (Task 1); the four SF kinds and `keptTriangleCount()` (Task 2).
- Step 2 of the frame order reads `cacheRefused` instead of `fallBackDisplay`.
- Index kind choice: with `filterHiddenSF`, the SF kind of the same layout and wire state; a `ccMesh` in the expanded layout then draws with `glDrawElements` and `TrianglesExpandedSF`.
- In entity picking with `filterHiddenSF`: no SF color attribute and no `ATTR_COL_FLAG`; position and the SF index kind only. Check every `glParams.showSF` read in the state setup for the picking case.
- `draw.count == 0`: the draw step issues no GL draw call and leaves the bindings at 0.

- [ ] **Step 1: Write the failing GL tests**, each comparing the cached image with the image of the same mesh with the cache switched off (`glBegin` path), `DifferingPixels == 0`:
  - `hiddenSFCachedEqualsFallback_data/…` in `TestMeshCachedDraw`: rows indexed, expanded (tri normals), wire indexed, wire expanded; NaN hidden, below start, above stop; all hidden; none hidden. Also assert the mesh used the cached path (no rebuild on a second frame; refusal counters unchanged).
  - `hiddenSFPickingEqualsFallback`: picking pass image equal; assert the SF color buffer was not bound (its rebuild count stays 0 when only picking ran).
  - `hiddenSFMotionFrameEqualsStillFrame`: mesh above `minLODTriangleCount`, camera motion flag on; image equals the still frame.
  - `hiddenSFSubMesh_data/…` in `TestSubMeshCachedDraw`: indexed and expanded; a row where the parent shows RGB and the sub-mesh shows the SF.
  - In `TestMeshCacheFreshness`: `hiddenSFChangeShowsNextFrame_data/…` rows `setMinDisplayed`, `setMaxDisplayed`, `showNaNValuesInGrey(true)`, `showNaNValuesInGrey(false)`, color scale `update()`, switch of displayed SF; next frame equals the `glBegin` image of the new state.
  - `switchToSFWithoutHiddenUsesUnfilteredKind`: after the switch, the unfiltered index kind is drawn and not rebuilt.
- [ ] **Step 2: Run** `ctest --preset win-release -R "TestMeshCachedDraw|TestSubMeshCachedDraw|TestMeshCacheFreshness" --output-on-failure` with `CC_TEST_REQUIRE_GL=1`. Expected: the new rows fail (images differ only where the per-frame path is not used, or the cached-path assertions fail).
- [ ] **Step 3: Implement** the path change, the kind choice, the picking attributes and the empty draw.
- [ ] **Step 4: Run** the full suite with `CC_TEST_REQUIRE_GL=1`. Expected: all pass. Report the renderer line of the GL harness.
- [ ] **Step 5: Commit** `perf: draw meshes with hidden SF values from the GPU cache (#11)` with the changed paths.

### Controller step after Task 3: measure on the owner's scene (not an implementer task)
- Build the app preset and a measurement copy with the timer patch from `.superpowers/diag-draw-timing.patch`, applied in a separate worktree of this branch (skill `instrumentation`).
- Start that copy with `CC_DIAG_DRAW_TIMING` set and `L:\scan projects\voyager\project.bin`; the owner runs "Test Frame Rate".
- Report: fps before (3.771, 3.807, 3.921 measured 2026-11-26) and after; "Merged mesh" note line shows `cached=1`.
- #3 and #11 close only after the owner sees the result and says so.

## Glossary
- `glBegin` path: the fallback draw; its triangle skip is the reference picture.
- cached path: the draw from per-mesh GPU buffers of the base spec.
- kept list: local triangle numbers whose 3 vertices all have an SF color.
- SF kind: one of the four new index kinds that hold only kept triangles.
- frame order step 2: the candidate test of the base spec "Path choice and LOD".
- prefix sum: running total of per-block kept counts; it gives each block its write offset.
