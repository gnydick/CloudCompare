# Mesh acceleration: every technique, implemented and tested — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Every mesh draws from its GPU cache when the budget lets it, with runs, culled blocks, a moving stride and GPU normal lines, and every technique is tested and measured.

**Architecture:**
- One draw sequence per index cache (Full, Kept, Moving) carries the run table (#9) and the block boxes (#19); one draw routine sends it.
- The residency (`ccGLMemoryResidency`) gets an owner index (#116), a shown flag (B-2), unused-kind trims (B-3) and a pinned texture holder (B-4).
- Generic code goes in `ccMeshBufferFill` (fills, runs) and `ccBlockBoxes` (boxes, ranges); the `glBegin` fallback and the light shader do not change.

**Tech Stack:** C++17, Qt 6.11 (OpenGL, Test, Widgets), OpenGL 2.1 compatibility context, MSVC, CMake presets.

**Spec:** `docs/superpowers/specs/2026-11-29-mesh-acceleration-design.md` (approved by the owner 2026-11-29: "yes, approved, go"). Its "Owner rulings" are verbatim and fixed. Related built design: `docs/superpowers/specs/2026-11-28-gpu-memory-qos-design.md`.

## Global Constraints
- Build: `cmd //c "M:\claude-tmp\env.bat cmake --build --preset win-release -- -k 0"` (the -k 0 is required: the CloudCompare.exe deployqt step fails, ticket #39).
- Tests: only `ctest --preset win-release -R <one regex>` (a `|` breaks inside cmd; one regex per call). Never `ctest --test-dir`; never run test exes directly. ctest shows no per-case QtTest lines, so each new test is proven by break-and-restore.
- "any tests need to make sure that the objects in the scene are centered on the view pivot point and zoomed out enough to hold the objects"
- Commits: `git commit -m "..." -- <paths>`; never `git add -A`, never `--no-verify`; simple git commands only; a correctness fix never rides in a performance commit.
- No new external dependency. Code from other projects is reference only.
- Generic code goes in the most sharable library location.
- Measurements: Release build, idle machine, clean `git status`, serial runs alternating before/after, median, configuration stated.
- Writing: ASD-STE100, bullets, each sentence at most one line.
- A "Measure" step runs after the Commit step of its task, with a clean `git status`.
- "Before" binaries: at the start of a task with a Measure step, copy the `bin` folder of the win-release build tree to `M:\claude-tmp\bench-before\task-<n>` (built from the clean parent commit).
- Test commands run through the env script: `cmd //c "M:\claude-tmp\env.bat ctest --preset win-release -R <regex>"`.
- A new file needs `git add -- <file>` before its commit.
- Start Task 1 only when `git status` is clean: another agent commits a sub-mesh fix in `ccGenericMesh.cpp` / `ccMeshGLCache.cpp` first.
- Paths are under `libs/qCC_db` unless a path says other. Line numbers are of HEAD `b31a393b`; read the code fresh.
- Spec rules R1-R5, B1-B5, T1-T4, M1-M4 apply to every task. Each task names the rules its tests prove.
- View rule in `qCC_db` GL tests (T1): `RenderWithViewRule(h, entity)` (`test/GLTestHarness.h:138`) is the harness form of `FitViewToObjects`.
- Partial view (T2): `ZoomedTowardPivot(h.lastView(), factor)` then `h.renderWithView(...)`, after a `RenderWithViewRule` that passed.
- Window tests (`libs/qCC_glWindow/test`) call `FitViewToObjects(win)` (`test/ViewFitHelpers.h:120`).
- The `glBegin` picture: `h.context().drawingFlags |= CC_NO_SHADER` (path `Fallback`). Clear the flag after.
- R2 helper: `CachedDrawTestHelpers::LitSplitCheck` (`test/CachedDrawTestHelpers.h:348`), generalized in Task 6.
- Every commit names its ticket number and summary line.
- Implementers and reviewers never spawn agents.
- Model tiers: implementer top tier (opus) for design-heavy code, mid tier (sonnet) for mechanical work; reviewers sonnet minimum.

## Review Focus
1. A visibility table shorter than the cloud (points added after the table): no vertex filter, a full draw, no stale kept list. Pinned in Task 6 (`shortTableDrawsFull`).
2. A material index at or above the material set size (a bad file): the cached draw reads no material outside the set and draws as `glBegin` does. Pinned in Task 9 (`materialIndexOutOfSetDrawsLikeGlBegin`).
3. A mesh or sub-mesh with 0 triangles, or a Kept sequence of 0 triangles: no run, no block, no draw call, no GL error. Pinned in Task 8 (`emptySequenceHasNoRuns`) and Task 12 (`emptySequenceMakesNoDrawCall`).
4. One texture file used by two materials, then changed on disk: its bytes count once, go back at the change, count again at the next bind. Pinned in Task 10 (`sharedTextureCountsOnce`, `fileChangedGivesBackThenRecounts`).
5. Vertices hidden while the camera moves: the Moving sequence follows the new Kept sequence in the next frame. Pinned in Task 14 (`keptChangeWhileMovingRebuildsMoving`).

---

### Task 0: Tickets

**Model:** implementer sonnet; reviewer sonnet.

**Files:** none (GitHub Issues on gnydick/CloudCompare, through `gh`).

**Interfaces:**
- Produces: four new ticket numbers that later commits name: T4 (technique 4), B2, B4, NRM (normals follow-up).

- [ ] **Step 1: File** with `gh issue create -R gnydick/CloudCompare`, each body in the project ticket shape, each naming its upstream issues ("Upstream: none known" when none):
  - T4: "Mesh GPU cache: fewer triangles while moving, with a display setting".
  - B2: "GPU memory budget: a hidden object gives way to a visible object".
  - B4: "GPU memory budget: count material textures, never evict them".
  - NRM: "Point cloud: decompressed normals stay stale after touchAllStamps".
- [ ] **Step 2: Comment** on each ticket of the spec "Tickets" list with the spec's text for it: #7, #9, #19, #29, #59, #63, #116.
- [ ] **Step 3: Record** the four numbers in the controller report. Expected: `gh issue view <n>` shows each title.

---

### Task 1: Mesh draw counters and benchmark scenes (spec Step 0, M3, M4)

**Model:** implementer sonnet; reviewer sonnet.
**Ticket:** #7 "Mesh GPU cache: meshes with hidden vertices still use the slow path" (tooling for #7, #9, #19, #59, #63).

**Files:**
- Modify: `include/ccGLDrawStats.h` (`CC_GL_DRAW_STATS_FIELDS`), `src/ccGenericMesh.cpp` (the three draw paths)
- Modify: `test/BenchMeshDraw.cpp`, `test/MeshFixtures.h`
- Create: `test/TestMeshDrawStats.cpp`; Modify: `test/CMakeLists.txt`

**Interfaces:**
- Produces:
  - `ccGLDrawStats` fields, all `std::uint64_t`, after `lodPasses` in the 8-byte group: `meshDrawCalls`, `trianglesSent`, `meshBlocksDrawn`, `meshBlocksTotal`, `meshRuns`.
  - Counting (only when `context.drawStats` is set): each GL draw call of a mesh adds 1 to `meshDrawCalls` and its triangles to `trianglesSent`.
  - The cached draw adds 1 to `meshRuns`, `meshBlocksDrawn`, `meshBlocksTotal` per draw until Tasks 9 and 12 count real runs and blocks.
  - The per-frame path and the `glBegin` path count calls and triangles only.
  - `MeshFixtures`: `bool HideVertices(Grid& grid, double share);` sets every k-th vertex hidden for the given share (deterministic).
  - `MeshFixtures`: `bool SetMaterialBlocks(Grid& grid, unsigned materialCount, bool alternate);` one material per block of triangles, or alternating per triangle.
  - `BenchMeshDraw` arguments after the existing ones, as `key=value`: `scene=grid|hidden30|materials16|materialsAlt|planes`, `count=<meshes>`, `zoom=<factor>`, `moving=0|1`, `limit=<triangles>`, `culling=0|1`, `normals=0|1`.
  - `BenchMeshDraw` prints the path and the five counters on each result line; a scene that takes the fallback path prints it and goes on (no stop).

- [ ] **Step 1: Write the failing tests in `TestMeshDrawStats.cpp`** (GL, view rule):
  - `cachedDrawCountsOneCall`: grid of 2048 triangles, RGB → `meshDrawCalls==1`, `trianglesSent==2048`, `meshRuns==1`, `meshBlocksDrawn==1`, `meshBlocksTotal==1`.
  - `fallbackDrawCountsKeptTriangles`: same grid, `CC_NO_SHADER` → `meshDrawCalls==1`, `trianglesSent==2048`.
  - `noRecordCountsNothing`: `drawStats` null → no crash; a record set after the draw stays 0.
  - `logLineNamesMeshFields`: `toLogLine()` contains `meshDrawCalls=` and `meshRuns=`.
- [ ] **Step 2: Run** `-R TestMeshDrawStats`. Expected: FAIL (the fields do not exist).
- [ ] **Step 3: Implement** the fields, the counts and the fixtures; extend `BenchMeshDraw` with the scene options.
- [ ] **Step 4: Run** `-R TestMeshDrawStats`, then `-R TestCloudDrawStats`. Expected: both PASS.
- [ ] **Step 5: Break and restore** each new test once (remove the count, see FAIL, restore).
- [ ] **Step 6: Baseline numbers** (M1, M2), after Step 7: run each scene of the spec "Measurement" sections by hand; record the lines in `.superpowers/sdd/mesh-acceleration/measurements.md`.
- [ ] **Step 7: Commit** `perf: mesh draw counters and benchmark scenes (#7 #9 #19 #59 #63)` with the explicit paths.

---

### Task 2: Normal lines on a cached mesh, today's code (#63 step 1, correctness)

**Model:** implementer sonnet; reviewer sonnet.
**Ticket:** #63 "Mesh GPU cache: draw normals as lines on a cached mesh".

**Files:**
- Create: `test/TestNormalLines.cpp`; Modify: `test/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing new. No product code changes in this task.

- [ ] **Step 1: Write the tests** (GL, view rule): grid mesh with normals, vertices cloud enabled, "Draw normals as lines" on the cloud.
  - `linesOnCachedMeshNoGLError`: draw → `glGetError()==GL_NO_ERROR`; a `ccLog` warning counter (`CachedDrawTestHelpers` log counter) sees no shader warning.
  - `meshStaysCached`: `mesh->lastDrawPath()==DrawPath::Cached`.
  - `linesAreDrawn`: the image differs from the image with the lines off in at least 1 pixel.
- [ ] **Step 2: Run** `-R TestNormalLines`. Expected: PASS.
  - A FAIL is a found bug: stop, report to the controller with the result line. No fix in this task.
- [ ] **Step 3: Break and restore** each test once (for example, lines off makes `linesAreDrawn` FAIL).
- [ ] **Step 4: Commit** `test: normal lines on the vertices of a cached mesh (#63)`.

---

### Task 3: Owner index in the residency (B-1)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** #116 "GPU memory list: per-draw cost grows with the number of meshes".

**Files:**
- Modify: `include/ccGLMemoryResidency.h`, `src/ccGLMemoryResidency.cpp`
- Test: `test/TestGLMemoryResidency.cpp`, `test/TestGLResidencyCost.cpp` (measurement)

**Interfaces:**
- Produces (private): `std::unordered_map<std::uint64_t, std::vector<ccGLMemoryReservation*>> m_ownerHolders;` under `m_mutex`.
  - Kept by `add`, `remove`, `setOwnerOf`.
  - `bytesOf`, `setRankOf`, `evictOwnerNow` and `targetsFor` read it; no full scan for one owner.
- Public API stays the same.

- [ ] **Step 1: Write the failing tests in `TestGLMemoryResidency.cpp`:**
  - `ownerIndexFollowsOwnerChange`: holder of owner 1 with 40 bytes; `setOwnerId(2)` → `bytesOf(1)==0`, `bytesOf(2)==40`.
  - `ownerIndexDropsDestroyedHolder`: two holders of owner 1; destroy one → `bytesOf(1)` is the other's bytes.
  - `setRankOfReachesEveryHolderOfOwner`: three holders of owner 1 → each `snapshot()` row of owner 1 has the new rank.
- [ ] **Step 2: Run** `-R TestGLMemoryResidency`. Expected: the new tests PASS on today's scan (they pin behaviour); record that.
- [ ] **Step 3: Implement** the index; the scans for one owner use it.
- [ ] **Step 4: Run** `-R TestGLMemoryResidency`, `-R TestGLResidencyThreads`, `-R TestGLResidencyExit`, `-R TestCloudBudget`. Expected: all PASS.
- [ ] **Step 5: Break and restore:** skip the index update in `setOwnerOf` → `ownerIndexFollowsOwnerChange` FAILS; restore.
- [ ] **Step 6: Measure** `-R TestGLResidencyCost` (M1, M2): 1000 and 4000 meshes, before (Task 2 HEAD) and after, alternating. Expected: 4000 meshes per-frame cost within 4x of 1000 (flat, not 16x). Write both lines in the ticket comment text of the report.
- [ ] **Step 7: Commit** `perf: one owner index for the GPU memory list (#116)`.

---

### Task 4: A hidden object gives way (B-2)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** B2 (Task 0) "GPU memory budget: a hidden object gives way to a visible object"; also #29 "Mesh GPU cache: no buffer eviction for hidden meshes".

**Files:**
- Modify: `include/ccGLMemoryBudget.h`, `src/ccGLMemoryBudget.cpp`, `include/ccGLMemoryResidency.h`, `src/ccGLMemoryResidency.cpp`
- Modify: `libs/qCC_glWindow/src/ccGLWindowInterface.cpp` (`endResidencyFrame`, near `:5401`), `src/ccPointCloud.cpp` (`drawMeOnly`: `markDrawn` on each draw, if not already)
- Test: `test/TestGLMemoryResidency.cpp`, `test/TestMeshCachedDraw.cpp`

**Interfaces:**
- Consumes: Task 3 owner index.
- Produces:
  - `ccGLMemoryReservation::markDrawn(rank, selected)` also stores shown = true, the view `residency.view()` and the frame `residency.frame()`.
  - `bool ccGLMemoryReservation::shown() const;`
  - `void ccGLMemoryResidency::endFrame();` clears shown for each holder of `view()` whose stored frame is not `frame()`; also for each holder whose stored frame is `ClaimExpiryFrames` or more behind.
  - `endResidencyFrame` calls `endFrame()` before `releaseRequested()`.
  - Order key: (shown ? 0 : 1, focused ? 0 : 1, rank). `lessImportant` and `targetsFor` use it.
  - `HolderInfo::shown` (bool).

- [ ] **Step 1: Write the failing no-GL tests in `TestGLMemoryResidency.cpp`** (local residency, limit 100):
  - `hiddenBetterRankIsTargetOfShownAsker`: A rank 1, 60 bytes, drawn in view 1 frame 1; frame 2 view 1, A not drawn, `endFrame()`; B rank 5 drawn, asks 60 → `Evicting`, A is a target.
  - `shownBetterRankIsNotTarget`: A drawn each frame → B rank 5 gets `Refused`.
  - `hiddenKeepsBytesWithRoomFree`: A hidden, 40 bytes; B asks 40 → `Taken`; A keeps 40.
  - `drawnInOneOfTwoViewsStaysShown`: A drawn in view 1 only; paints of view 2 end → `A.shown()`; both draw orders give the same result.
  - `viewThatNeverPaintsExpires`: A drawn in view 1; `ClaimExpiryFrames` paints of view 2 → not shown.
  - `pickingDrawKeepsShown`: `markDrawn` with no `beginFrame` between → shown stays.
- [ ] **Step 2: Write the failing GL test** `TestMeshCachedDraw::hiddenMeshGivesWayToRefusedMesh`:
  - Two meshes, limit for one; the test calls `beginFrame(view)` / `endFrame()` / `releaseRequested()` around each render, as the window does.
  - Draw A (rank 1, resident), then B (rank 5, refused); hide A; two paints → B `lastDrawPath()==Cached`, A holds 0 bytes.
- [ ] **Step 3: Run** `-R TestGLMemoryResidency`, then `-R TestMeshCachedDraw`. Expected: FAIL.
- [ ] **Step 4: Implement.**
- [ ] **Step 5: Run** `-R TestGLMemoryResidency`, `-R TestMeshCachedDraw`, `-R TestCloudBudget`, `-R TestWindowGPUResidency`, `-R TestGPUMemoryPanel`. Expected: all PASS.
- [ ] **Step 6: Break and restore** each new test once.
- [ ] **Step 7: Check** `-R TestGLResidencyCost` stays flat (no measurement report needed: a rule change).
- [ ] **Step 8: Commit** `feat: a hidden object gives its GPU memory to a shown one (#<B2> #29)`.

---

### Task 5: Visibility stamp (#7, part 1)

**Model:** implementer sonnet; reviewer sonnet.
**Ticket:** #7 "Mesh GPU cache: meshes with hidden vertices still use the slow path".

**Files:**
- Modify: `include/ccGenericPointCloud.h` (`:168-176`), `src/ccGenericPointCloud.cpp` (`clear`, `:63`; file load), `src/ccPointCloud.cpp` (`touchAllStamps`; `resetVisibilityArray`, `invertVisibilityArray`, `unallocateVisibilityArray`)
- Modify (const reads in draw paths): `src/ccGenericMesh.cpp:279`, `:983`; `src/ccSubMesh.cpp:215`; `src/ccPolyline.cpp:240`, `:980`
- Test: `test/TestSourceStamps.cpp`, `test/TestMeshCacheFreshness.cpp`

**Interfaces:**
- Produces: `ccChangeStamp& ccGenericPointCloud::visibilityStamp() const;` (mutable member `m_visibilityStamp`).
  - Touched by: `resetVisibilityArray`, `invertVisibilityArray`, `unallocateVisibilityArray`, the file load, the non-const `getTheVisibilityArray()`, `ccPointCloud::touchAllStamps`, `ccGenericPointCloud::clear`.
  - Each draw-path read of the table uses a const reference (`std::as_const` or a const cloud).

- [ ] **Step 1: Write the failing tests:**
  - `TestSourceStamps::visibilityWritersTouchStamp` (data rows, one per writer above, plus `swapPoints`): `current()` true after the write.
  - `TestMeshCacheFreshness::drawDoesNotTouchVisibilityStamp` (GL): a mesh with a table; draw twice → the stamp is not touched by the draws.
- [ ] **Step 2: Run** `-R TestSourceStamps`, `-R TestMeshCacheFreshness`. Expected: FAIL.
- [ ] **Step 3: Implement** the stamp, the touches and the const reads.
- [ ] **Step 4: Run** the same two, then `-R TestMeshDrawPaths`. Expected: PASS.
- [ ] **Step 5: Break and restore** one writer row and the draw test.
- [ ] **Step 6: Commit** `perf: a change stamp for the visibility table (#7)`.

---

### Task 6: Hidden vertices on the cached path (#7, part 2; technique 3a)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** #7 "Mesh GPU cache: meshes with hidden vertices still use the slow path".

**Files:**
- Modify: `include/ccGenericMesh.h` (`DisplayFlags`), `src/ccGenericMesh.cpp` (`evaluateDisplayFlags` `:261-371`, `prepareCachedDraw` `:516-720`)
- Modify: `include/ccMeshGLCache.h`, `src/ccMeshGLCache.cpp` (kinds, `KeptList`, `prepare`, `peakBytes`)
- Modify: `include/ccMeshBufferFill.h`, `src/ccMeshBufferFill.cpp` (`KeptTriangles`, `:457`)
- Test: `test/TestMeshBufferFill.cpp`, `test/TestMeshDisplayFlags.cpp`, `test/TestMeshCachedDraw.cpp`, `test/TestSubMeshCachedDraw.cpp`, `test/TestMeshCacheFreshness.cpp`, `test/CachedDrawTestHelpers.h`

**Interfaces:**
- Consumes: Task 5 `visibilityStamp()`.
- Produces:
  - `DisplayFlags::filterHiddenVertices` = `visibilityFiltering`. `cacheRefused` no longer reads `visibilityFiltering`.
  - `fallBackDisplay = cacheRefused || filterHiddenSF || filterHiddenVertices`.
  - Kinds renamed: `TrianglesIndexedKept`, `TrianglesExpandedKept`, `WireIndexedKept`, `WireExpandedKept`.
  - `struct ccMeshKeepFilters { bool hiddenSF = false; bool hiddenVertices = false; };` in `ccMeshGLCache.h`.
  - `ccMeshCachePrepare ccMeshIndexCache::prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, const ccMeshKeepFilters& filters, QString& warning);`
  - `ccMeshCachePrepare ccMeshIndexCache::peakBytes(unsigned kindBits, const ccMeshKeepFilters& filters, std::uint64_t& peak, QString& warning);`
  - `KeptList` stores both filter flags and `visibilityStamp`; its stamps: triangles, sub-mesh, SF, colour scale, visibility.
  - `void ccMeshBufferFill::KeptTriangles(const ccGenericMesh& mesh, const ccScalarField* sf, const ccGenericPointCloud::VisibilityTableType* visibility, std::vector<unsigned>& kept, ccParallel::Mode mode);`
    - Null = that filter off; at least one is not null. Kept test in `glBegin` order (`:1492-1516`): 3 vertices `POINT_VISIBLE`, then 3 vertices with an SF colour.
  - `CachedDrawTestHelpers::DrawnTrianglesMesh(ccGenericMesh& source, const std::vector<unsigned>& local)` → `std::unique_ptr<ccMesh>`: a mesh of only those triangles, same order. `KeptTrianglesMesh` calls it.
  - `CachedDrawTestHelpers::LitSplitCheck` gets an overload that takes the shader image of the drawn triangles: `QString LitSplitCheck(const QImage& cached, const QImage& glBeginRef, const QImage& shaderOfDrawn);`
  - `CachedDrawTestHelpers::ReleaseAndRedraw(GLTestHarness& h, ccGenericMesh& mesh)` → `QImage` (T3: `releaseGLCache()`, then a cached draw).

- [ ] **Step 1: Write the failing no-GL tests:**
  - `TestMeshBufferFill::keptHiddenVerticesEqualsBruteForce`: 30 % hidden; equals a brute-force loop; Serial equals Parallel.
  - `TestMeshBufferFill::keptBothFiltersEqualsBruteForce`: hidden SF values and hidden vertices.
  - `TestMeshBufferFill::everyVertexHiddenKeepsNone`.
  - `TestMeshDisplayFlags`: a table sets `filterHiddenVertices`, not `cacheRefused`; `fallBackDisplay` stays true.
- [ ] **Step 2: Write the failing GL tests** (T1, T3: cached, `glBegin`, `ReleaseAndRedraw`):
  - `TestMeshCachedDraw::hiddenVerticesR1` (light off, data rows: indexed, expanded, wire, with hidden SF values, every vertex hidden) → 0 differing pixels.
  - `TestMeshCachedDraw::hiddenVerticesR2` (light on, same rows) → `LitSplitCheck` empty.
  - `TestMeshCachedDraw::hiddenVerticesPickingR5`: picking draw equals the `glBegin` picking draw.
  - `TestMeshCachedDraw::hiddenVerticesPathIsCached`: `lastDrawPath()==Cached`.
  - `TestMeshCachedDraw::shortTableDrawsFull` (Review Focus 1): add points after the table → the picture equals a mesh with no table.
  - `TestSubMeshCachedDraw::hiddenVerticesSubMeshR1`.
  - `TestMeshCacheFreshness::hideOneMoreVertexNextFrame` (T4).
- [ ] **Step 3: Run** `-R TestMeshBufferFill`, `-R TestMeshDisplayFlags`, `-R TestMeshCachedDraw`, `-R TestSubMeshCachedDraw`, `-R TestMeshCacheFreshness`. Expected: FAIL.
- [ ] **Step 4: Implement.** The refused branch (`releaseFamilyForSlowPath`, `:573-579`) keeps `glBegin` for a filtered mesh (B3).
- [ ] **Step 5: Run** the five, then `-R TestMesh` and `-R TestSubMesh`. Expected: all PASS.
- [ ] **Step 6: Break and restore** each new test once.
- [ ] **Step 7: Measure** (M1, M2): `BenchMeshDraw 10000000 21 RGB scene=hidden30`, before (Task 5 HEAD) and after; also the rebuild time of one table change. Record in `measurements.md`.
- [ ] **Step 8: Commit** `perf: meshes with hidden vertices draw from the GPU cache (#7)`.

---

### Task 7: Textured and multi-material pictures with the light off (#9, first task; owner stop)

**Model:** implementer sonnet; reviewer sonnet.
**Ticket:** #9 "Mesh GPU cache: meshes with several materials or textures still use the slow path".

**Files:**
- Create: `test/TestMeshMaterialDraw.cpp`; Modify: `test/CMakeLists.txt`, `test/MeshFixtures.h` (a textured grid: `bool MakeTexturedGrid(unsigned triangleCount, unsigned materialCount, Grid& grid);` with in-memory `QImage` textures)

**Interfaces:**
- Produces: `MeshFixtures::MakeTexturedGrid` for Tasks 9 and 10.

- [ ] **Step 1: Write the tests** (GL, view rule, light off):
  - `texturedOneMaterialShaderEqualsGlBegin`: one textured material; cached draw against `CC_NO_SHADER` draw → count the differing pixels.
  - `twoMaterialsNoTextureShaderEqualsGlBegin`: per-frame shader draw of each material's triangles as its own single-material mesh, into one image, against the `glBegin` draw of the 2-material mesh.
- [ ] **Step 2: Run** `-R TestMeshMaterialDraw` and report both counts with the result line.
- [ ] **Step 3: STOP (owner check).**
  - Both counts 0: R1 holds for textures and materials. Go on to Task 8.
  - Any count above 0: stop all #9 work. Report the counts and the PNG paths (`CC_TEST_DUMP_DIR`). The controller asks the owner which look is the reference.
- [ ] **Step 4: Commit** `test: textured and multi-material pictures, shader against glBegin, light off (#9)`.

---

### Task 8: Material index stamp and run table (#9, part 2)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** #9 "Mesh GPU cache: meshes with several materials or textures still use the slow path".

**Files:**
- Modify: `include/ccMesh.h`, `src/ccMesh.cpp` (`resetHasUniqueMaterial`; `swapTriangles` `:1635`; removal `:2100`)
- Modify: `include/ccMeshBufferFill.h`, `src/ccMeshBufferFill.cpp`
- Modify: `include/ccMeshGLCache.h`, `src/ccMeshGLCache.cpp`
- Test: `test/TestMeshBufferFill.cpp`, `test/TestMeshStamps.cpp`

**Interfaces:**
- Consumes: Task 6 `KeptList`, `ccMeshKeepFilters`.
- Produces:
  - `ccChangeStamp& ccMesh::materialIndexStamp() const;` touched by `resetHasUniqueMaterial()`, `swapTriangles`, triangle removal.
  - `enum class ccMeshSequence { Full, Kept };` in `ccMeshGLCache.h` (Task 14 adds `Moving`).
  - `struct ccMeshBufferFill::Run { unsigned first; unsigned count; int material; };` offsets in triangles of the sequence.
  - `void ccMeshBufferFill::MaterialRuns(const ccGenericMesh& mesh, const std::vector<unsigned>* sequence, std::vector<Run>& runs, ccParallel::Mode mode);`
    - Null sequence = Full. One run per maximal range of equal `getTriangleMtlIndex`. An index below 0 is its own value. May throw `std::bad_alloc`.
  - `const std::vector<ccMeshBufferFill::Run>* ccMeshIndexCache::runs(ccMeshSequence sequence, const ccMeshKeepFilters& filters);`
    - Made on demand; made again when a stamp differs: triangles, sub-mesh, the kept list stamps (Kept), `materialIndexStamp` of the parent. Null on allocation failure.
  - A sub-mesh reads the material indexes through its own local triangles.

- [ ] **Step 1: Write the failing no-GL tests:**
  - `TestMeshBufferFill::runsEqualBruteForce` (blocks of 16; alternating; one material): Serial equals Parallel equals a brute-force scan.
  - `TestMeshBufferFill::negativeIndexIsARun`: indexes `0,0,-1,-1,1` → 3 runs.
  - `TestMeshBufferFill::runsOfKeptSequence`: runs over a kept list equal the scan of the kept triangles.
  - `TestMeshBufferFill::emptySequenceHasNoRuns` (Review Focus 3).
  - `TestMeshStamps::materialIndexWritersTouchStamp` (rows: `setTriangleMtlIndex` path through `resetHasUniqueMaterial`, `setTriangleMtlIndexesTable`, `swapTriangles`, triangle removal).
- [ ] **Step 2: Run** `-R TestMeshBufferFill`, `-R TestMeshStamps`. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the same two, then `-R TestMeshGLCache`. Expected: PASS.
- [ ] **Step 5: Break and restore** each new test once.
- [ ] **Step 6: Commit** `perf: a material run table per draw sequence (#9)`.

---

### Task 9: One draw call per run (#9, part 3; technique 3b)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** #9 "Mesh GPU cache: meshes with several materials or textures still use the slow path".

**Files:**
- Modify: `include/ccGenericMesh.h`, `src/ccGenericMesh.cpp` (`evaluateDisplayFlags` `:338`, `:365-366`; `CachedDraw` `:461`; `DrawFromCaches` `:848`; the material and texture block `:1171-1187`)
- Test: `test/TestMeshMaterialDraw.cpp`, `test/TestMeshDisplayFlags.cpp`, `test/TestSubMeshCachedDraw.cpp`, `test/TestMeshCacheFreshness.cpp`, `test/TestMeshDrawStats.cpp`

**Interfaces:**
- Consumes: Task 8 `runs()`, `ccMeshSequence`; Task 6 kinds.
- Produces:
  - `cacheRefused` no longer reads `(applyMaterials || showTextures) && !uniqueMaterial`.
  - `CachedDraw` gets `ccMeshSequence sequence`, `const std::vector<ccMeshBufferFill::Run>* runs`, `std::vector<ccBlockBoxes::Range> ranges` (one range of the whole sequence until Task 12).
  - `void ccGenericMesh::drawSequence(QOpenGLFunctions_2_1* glFunc, const CC_DRAW_CONTEXT& context, const DisplayFlags& flags, const CachedDraw& draw);` replaces `DrawFromCaches`.
    - Per run, in sequence order: the state calls of the `glBegin` loop (`:1547-1599`), with the `applyGL` arguments of today's cached call (`:1176`).
    - An index below 0, or at or above the set size: the default material, as `glBegin`.
    - Texture ID 0 or no texture: `GL_TEXTURE_2D` off and the program without the texture attribute.
    - Full sequence of a `ccMesh`, expanded layout, no wire: `glDrawArrays(first*3, count*3)`; else `glDrawElements` with the offset into the sequence's index buffer.
    - A wire kind scales triangle offsets by its index entries per triangle.
    - Materials not shown, or entity picking: one run of the whole range.
  - `meshRuns` counts the runs sent.

- [ ] **Step 1: Write the failing tests:**
  - `TestMeshDisplayFlags`: several materials, materials shown → `cacheRefused` false.
  - `TestMeshMaterialDraw` (T3, data rows: 2 materials no texture; 2 textures; a triangle with index -1; a material with texture ID 0; with wire; with hidden vertices; with hidden SF values):
    - `materialsR1` (light off) → 0 differing pixels against `glBegin`.
    - `materialsR2` (light on) → coverage equals `glBegin`; colours equal the reference: each material's triangles as a single-material cached mesh, in sequence order, in one image.
    - `materialsPathIsCached`, `materialsRunCount` (`meshRuns` equals the run table size).
    - `materialIndexOutOfSetDrawsLikeGlBegin` (Review Focus 2).
    - `blendedOverlapOrder`: two overlapping blended materials → R1.
    - `pickingOneRun`: picking draw `meshRuns==1`; equals the `glBegin` picking draw (R5).
  - `TestSubMeshCachedDraw::oneMaterialSubMeshOfMultiMaterialParentIsCached`; `subMeshMaterialsR1`.
  - `TestMeshCacheFreshness::changeOneTriangleMaterialNextFrame` (T4).
- [ ] **Step 2: Run** `-R TestMeshMaterialDraw`, `-R TestMeshDisplayFlags`, `-R TestSubMeshCachedDraw`, `-R TestMeshCacheFreshness`. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the four, then `-R TestMesh`, `-R TestSubMesh`. Expected: all PASS.
- [ ] **Step 5: Break and restore** each new test once.
- [ ] **Step 6: Measure** (M1, M2): `scene=materials16` and `scene=materialsAlt` at 5M triangles, before and after; the owner's textured OBJ files: run count and frame time. Record in `measurements.md`.
- [ ] **Step 7: Commit** `perf: meshes with several materials or textures draw from the GPU cache (#9)`.

---

### Task 10: Texture bytes count, never evict (B-4)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** B4 (Task 0) "GPU memory budget: count material textures, never evict them".

**Files:**
- Modify: `include/ccMaterialDB.h`, `src/ccMaterialDB.cpp` (`addOpenGLTexture` `:151`, `onFileChanged` `:69`, `removeTexture` `:147`, `removeOpenGLTexture` `:159`, `releaseAllOpenGLTextures` `:171`)
- Modify: `include/ccGLMemoryBudget.h`, `src/ccGLMemoryBudget.cpp`, `include/ccGLMemoryResidency.h`, `src/ccGLMemoryResidency.cpp`
- Modify: `libs/CCAppCommon/src/ccGPUMemoryPanel.cpp` (skip the pinned holder's row)
- Test: `test/TestGLMemoryResidency.cpp`, `test/TestMeshMaterialDraw.cpp`, `libs/CCAppCommon/test/TestGPUMemoryPanel.cpp`

**Interfaces:**
- Produces:
  - `void ccGLMemoryReservation::setPinned(bool pinned);` a pinned holder: `reserveFor` always `Taken`; never a target; no rank; no panel row.
  - After a pinned growth, the residency calls `trimToLimit()`; textures alone above the limit: every buffer holder is a target, one log line `[GPU memory] textures alone use <n> bytes, above the budget <limit>`.
  - `ccMaterialDB` holds one pinned reservation; bytes = width × height × 4 per file name, counted once.
  - `std::uint64_t ccMaterialDB::textureBytes() const;`

- [ ] **Step 1: Write the failing tests:**
  - `TestGLMemoryResidency::pinnedAskAboveRoomSucceedsAndNamesTargets`; `pinnedIsNeverTarget`; `pinnedHasNoRow` (owners() / panel rule).
  - `TestMeshMaterialDraw::texturedMeshAddsTextureBytes`: `inUse()` grows by w×h×4; `ccMaterial::ReleaseTextures()` gives them back.
  - `TestMeshMaterialDraw::sharedTextureCountsOnce`, `fileChangedGivesBackThenRecounts` (Review Focus 4).
  - `TestMeshMaterialDraw::textureFillingBudgetSendsCloudToRam`: the cloud draws from RAM; the texture still draws.
  - `TestGPUMemoryPanel::pinnedHolderHasNoRow`.
- [ ] **Step 2: Run** `-R TestGLMemoryResidency`, `-R TestMeshMaterialDraw`, `-R TestGPUMemoryPanel`. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the three, then `-R TestCloudBudget`, `-R TestMeshCachedDraw`. Expected: PASS.
- [ ] **Step 5: Break and restore** each new test once.
- [ ] **Step 6: Measure:** load the owner's textured files; record the texture bytes from the log.
- [ ] **Step 7: Commit** `feat: material textures count in the GPU memory budget, never evicted (#<B4>)`.

---

### Task 11: Triangle block boxes and the skipped-block share (#19, first task)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** #19 "Spatial blocks with frustum culling for very large meshes".

**Files:**
- Modify: `include/ccBlockBoxes.h`, `src/ccBlockBoxes.cpp`
- Modify: `include/ccMeshGLCache.h`, `src/ccMeshGLCache.cpp`
- Modify: `test/BenchMeshDraw.cpp` (prints the share with `culling=1` and `zoom=`)
- Test: `test/TestBlockBoxes.cpp`

**Interfaces:**
- Produces:
  - `void ccBlockBoxes::ComputeTriangles(const CCVector3* points, const unsigned* triangleVertices, std::size_t triangleCount, std::size_t blockSize, std::vector<Box>& boxes, ccParallel::Mode mode);` `triangleVertices`: 3 vertex numbers per triangle, in sequence order.
  - `static std::optional<ViewTest> ccBlockBoxes::ViewTest::MakeForPixels(const double projection[16], const double modelView[16], const int viewport[4], double marginPixels);` and `FromGLForPixels(QOpenGLFunctions_2_1* gl, double marginPixels)`.
  - Margin: 1 pixel for triangles; half the line width plus 1 pixel for wire.
  - `constexpr std::size_t ccMeshBlockTriangles = 65536;` (`ccChunk::SIZE`) in `ccMeshGLCache.h`.
  - `const std::vector<ccBlockBoxes::Box>* ccMeshIndexCache::blockBoxes(ccMeshSequence sequence, const ccMeshKeepFilters& filters);` stamps: the points stamp, the sequence stamps. Null on allocation failure or `!RangesFit`.

- [ ] **Step 1: Write the failing no-GL tests in `TestBlockBoxes.cpp`:**
  - `triangleBoxHoldsEveryVertex`; `triangleBoxesSerialEqualsParallel`; `pixelMarginViewTest` (a box 0.5 pixel outside is visible with margin 1).
- [ ] **Step 2: Run** `-R TestBlockBoxes`. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `-R TestBlockBoxes`, `-R TestMeshGLCache`. Expected: PASS.
- [ ] **Step 5: Break and restore** each new test once.
- [ ] **Step 6: Measure the share** of skipped blocks at zoom 1, 4, 16 (T2), for a scan mesh and an OBJ of the owner; blocks of 65,536 and 16,384. Record in `measurements.md`.
- [ ] **Step 7: Report** the shares to the controller (see spec gap G1: "poor" has no threshold). The controller decides with the owner whether to file "Mesh culling: sort triangles by space". Task 12 goes on either way.
- [ ] **Step 8: Commit** `perf: triangle block boxes for mesh culling (#19)`.

---

### Task 12: Frustum culling of blocks (#19, part 2; technique 5)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** #19 "Spatial blocks with frustum culling for very large meshes".

**Files:**
- Modify: `include/ccGenericMesh.h`, `src/ccGenericMesh.cpp` (`drawSequence`, `prepareCachedDraw`)
- Modify: `include/ccMeshBufferFill.h`, `src/ccMeshBufferFill.cpp`
- Test: `test/TestMeshBufferFill.cpp`; Create: `test/TestMeshCulling.cpp`; Modify: `test/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 11 `blockBoxes`, `ViewTest::FromGLForPixels`; Task 9 `drawSequence`, `CachedDraw::ranges`.
- Produces:
  - `static void ccGenericMesh::SetBlockCullingEnabled(bool state);` and `static bool IsBlockCullingEnabled();` (default on).
  - `struct ccMeshBufferFill::RunRanges { int material; std::vector<ccBlockBoxes::Range> ranges; };`
  - `void ccMeshBufferFill::CutAtRuns(const std::vector<Run>& runs, const std::vector<ccBlockBoxes::Range>& ranges, std::vector<RunRanges>& out);` sequence order kept.
  - `drawSequence` sends the visible ranges: `glMultiDrawArrays` (Full, `ccMesh`, expanded, no wire), else `glMultiDrawElements`. No visible block: no draw call.
  - The cull runs after the residency calls (`markDrawn` stays, B-2).
  - `meshBlocksDrawn`, `meshBlocksTotal` count real blocks.

- [ ] **Step 1: Write the failing tests:**
  - `TestMeshBufferFill::cutAtRunsKeepsTriangleSet`: the cut ranges cover the same triangles as the visible blocks, in order.
  - `TestMeshCulling` (each compares culling on and off, 0 differing pixels, R4):
    - `fullViewDrawsAllBlocks` (T1).
    - `zoomedInSkipsBlocks` (T2): `meshBlocksDrawn < meshBlocksTotal`.
    - `emptyViewNoDrawCall`: `meshDrawCalls==0`, `meshBlocksDrawn==0`.
    - `emptySequenceMakesNoDrawCall` (Review Focus 3): every vertex hidden.
    - `triangleCrossesViewEdge`; `wideWireAtEachEdge`.
    - `withGLTransformation`; `pickingEqual` (R5); `withMaterials`; `movingFrame` (with `cameraMoving`).
    - `moveVertexOutOfBoxNextFrame` (T4).
- [ ] **Step 2: Run** `-R TestMeshBufferFill`, `-R TestMeshCulling`. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the two, then `-R TestMesh`, `-R TestSubMesh`. Expected: all PASS.
- [ ] **Step 5: Break and restore** each new test once.
- [ ] **Step 6: Measure** (M1, M2): 50M triangles, `zoom=16`, `culling=1` against `culling=0`. Record in `measurements.md`.
- [ ] **Step 7: Commit** `perf: mesh blocks out of view are not drawn (#19)`.

---

### Task 13: "Triangles drawn while moving" setting (technique 4, part 1)

**Model:** implementer sonnet; reviewer sonnet.
**Ticket:** T4 (Task 0) "Mesh GPU cache: fewer triangles while moving, with a display setting".

**Files:**
- Modify: `include/ccGLDecimStep.h` (`:39`), `include/ccGLDrawContext.h` (`:130`, `:198`)
- Modify: `libs/qCC_glWindow/include/ccGuiParameters.h` (`:106-111`), `libs/qCC_glWindow/src/ccGuiParameters.cpp`, `libs/qCC_glWindow/src/ccGLWindowInterface.cpp` (`:1912-1913`)
- Modify: `libs/CCAppCommon/src/ccDisplaySettingsDlg.cpp`, `libs/CCAppCommon/ui/displaySettingsDlg.ui` (beside `:764-771`)
- Test: `libs/CCAppCommon/test/TestDisplaySettingsDlg.cpp`

**Interfaces:**
- Produces:
  - `constexpr unsigned ccGLDefaultMovingMeshTriangleCount = 100000000;` beside `ccGLDefaultMovingCloudPointCount`.
  - `CC_DRAW_CONTEXT::movingMeshTriangleCount` (unsigned, default the constant); the window copies the parameter each paint.
  - `ccGui::ParamStruct::movingMeshTriangleCount`; key `movingMeshTriangleCount`, group `OpenGL`; clamp [100000, UINT_MAX].
  - Dialog row "Triangles drawn while moving", in millions, objectName `movingMeshTriangleCountSpinBox`.

- [ ] **Step 1: Write the failing tests** in `TestDisplaySettingsDlg.cpp`, the same shape as the `movingCloudPointCount` tests: `movingMeshTriangleCountDefault`, `...Persists`, `...Clamps`, `dialogAppliesMovingMeshTriangleCount`.
- [ ] **Step 2: Run** `-R TestDisplaySettingsDlg`. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `-R TestDisplaySettingsDlg`, `-R TestCloudBudgetSetting`. Expected: PASS.
- [ ] **Step 5: Break and restore** one test.
- [ ] **Step 6: Commit** `feat: "Triangles drawn while moving" display setting (#<T4>)`.

---

### Task 14: Moving sequence on the cached path (technique 4, part 2)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** T4 (Task 0) "Mesh GPU cache: fewer triangles while moving, with a display setting".

**Files:**
- Modify: `include/ccMeshGLCache.h`, `src/ccMeshGLCache.cpp`, `include/ccMeshBufferFill.h`, `src/ccMeshBufferFill.cpp`
- Modify: `include/ccGenericMesh.h`, `src/ccGenericMesh.cpp` (`prepareCachedDraw`, the reserve `:715-724`, `drawSequence`)
- Modify: `include/ccGLMemoryBudget.h`, `src/ccGLMemoryBudget.cpp` (the optional reserve)
- Test: `test/TestMeshBufferFill.cpp`; Create: `test/TestMeshMovingDraw.cpp`; Modify: `test/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 13 `movingMeshTriangleCount`; Tasks 8, 11, 12 (runs, boxes, ranges per sequence).
- Produces:
  - `ccMeshSequence::Moving`.
  - Kinds `TrianglesIndexedMoving`, `TrianglesExpandedMoving`, `WireIndexedMoving`, `WireExpandedMoving`; stamps: the source sequence's stamps and N.
  - `void ccMeshBufferFill::StrideTriangles(std::size_t sourceCount, const std::vector<unsigned>* source, unsigned step, std::vector<unsigned>& out);` every N-th entry, from entry 0.
  - `N = ccGLDecimStepExact(sequenceCount, context.movingMeshTriangleCount)`.
  - Moving draw only when `N > 1`, `context.cameraMoving` and `context.decimateMeshOnMove`. Still frames and entity picking: Full or Kept.
  - Optional reserve (B5): the Moving kinds ask only for room left (free room and unused kinds, after Task 16); else the draw is full and the family stays resident. They never name whole-object targets.
  - Mechanism: `bool ccGLMemoryReservation::reserveOptional(std::uint64_t bytes);` true and taken when `roomFor` covers it; never names targets.

- [ ] **Step 1: Write the failing tests:**
  - `TestMeshBufferFill::strideIsEveryNth`; `strideCountAtOrBelowLimit`.
  - `TestMeshMovingDraw` (T1):
    - `stillFrameLowLimitIsFull` (R3): equals the full picture.
    - `movingFrameSendsCeilCountOverN`: `trianglesSent == ceil(count / N)`.
    - `defaultLimitBuildsNoMovingKind`: equals the still picture; no Moving slot built.
    - `textureAndWireStayWhileMoving`.
    - `noRoomForMovingKindsDrawsFull`: the family stays resident; `trianglesSent==count`.
    - `decimateMeshOnMoveOffDrawsFull`.
    - `uncachedMeshKeepsPointReduction`: cache off → today's points reduction.
    - `pickingWhileMovingUsesFull` (R5).
    - `keptChangeWhileMovingRebuildsMoving` (Review Focus 5).
- [ ] **Step 2: Run** `-R TestMeshBufferFill`, `-R TestMeshMovingDraw`. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the two, then `-R TestMesh`, `-R TestSubMesh`, `-R TestCloudBudget`. Expected: all PASS.
- [ ] **Step 5: Break and restore** each new test once.
- [ ] **Step 6: Measure** (M1, M2): 50M triangles, `moving=1`, `limit=10000000` against no limit: frame time and `trianglesSent`.
- [ ] **Step 7: Commit** `perf: fewer triangles while moving on the GPU cache path (#<T4>)`.

---

### Task 15: Measure the default triangle count (technique 4, part 3)

**Model:** implementer sonnet; reviewer sonnet.
**Ticket:** T4 (Task 0) "Mesh GPU cache: fewer triangles while moving, with a display setting".

**Files:**
- Modify: `include/ccGLDecimStep.h` (the constant), `libs/CCAppCommon/test/TestDisplaySettingsDlg.cpp` (the default value)

- [ ] **Step 1: Measure** on the owner's GPU (M1, M2): one lit, RGB, indexed mesh, T1 view, `full` timing, still; 1M, 10M, 50M, 100M, 150M, 200M triangles.
- [ ] **Step 2: Pick** the largest count whose median frame is at most 10 ms (linear between two measured points). Round down to a million.
- [ ] **Step 3: Set** `ccGLDefaultMovingMeshTriangleCount` and the default test value to it.
- [ ] **Step 4: Run** `-R TestDisplaySettingsDlg`. Expected: PASS.
- [ ] **Step 5: Commit** `perf: measured default of "Triangles drawn while moving" (#<T4>)`, with the table in the message body.

---

### Task 16: Unused buffer kinds give room first (B-3)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** #29 "Mesh GPU cache: no buffer eviction for hidden meshes".

**Files:**
- Modify: `include/ccGLMemoryBudget.h`, `src/ccGLMemoryBudget.cpp`, `include/ccGLMemoryResidency.h`, `src/ccGLMemoryResidency.cpp`
- Modify: `include/ccMeshGLCache.h`, `src/ccMeshGLCache.cpp`, `include/ccPointCloudGLCache.h`, `src/ccPointCloudGLCache.cpp`
- Test: `test/TestGLMemoryResidency.cpp`, `test/TestMeshCachedDraw.cpp`, `test/TestMeshMovingDraw.cpp`

**Interfaces:**
- Consumes: Task 4 order key; Task 14 Moving kinds and `reserveOptional`.
- Produces:
  - Each cache records, per kind, the frame of the last ask.
  - `void ccGLMemoryReservation::setUnused(std::function<std::uint64_t()> unusedBytes, std::function<void()> trimUnused);` the owner reports and releases its unused kinds (no GL call needed in the callback, or the context is current).
  - Room order for an asker: free room; then unused kinds of every holder, least important first; then whole objects of a larger key (today's rule). The asker's own unused kinds go before it is refused.
  - Trims follow the eviction timing: at the next draw of the owner, or in `releaseRequested()`.
  - All-or-none: a trim releases only kinds no draw asked in the last ended paint.

- [ ] **Step 1: STOP for spec gap G2 (two views).** The controller gets the owner ruling on a family drawn in two views with different kinds. Do not pick the answer.
- [ ] **Step 2: Write the failing tests:**
  - `TestGLMemoryResidency::unusedBytesNamedBeforeWholeObject`; `betterRankLosesOnlyUnusedKinds`; `askerGivesOwnUnusedBeforeRefusal`.
  - `TestMeshCachedDraw::leaveWireframeKindStaysWithRoom`; `wireKindGoesWhenOtherMeshNeedsRoom`; `pictureAfterTrimEqualsBefore` (R1).
  - `TestMeshMovingDraw::stopThenMoveBuildsNothing`: Moving kinds stay with room free.
- [ ] **Step 3: Run** `-R TestGLMemoryResidency`, `-R TestMeshCachedDraw`, `-R TestMeshMovingDraw`. Expected: FAIL.
- [ ] **Step 4: Implement.**
- [ ] **Step 5: Run** the three, then `-R TestCloud`, `-R TestMesh`, `-R TestGPUMemoryPanel`. Expected: all PASS.
- [ ] **Step 6: Break and restore** each new test once.
- [ ] **Step 7: Commit** `feat: unused GPU buffer kinds give room before whole objects (#29)`.
- [ ] **Step 8: Report** that #29 can close (B-2 and B-3 done).

---

### Task 17: Normal lines from GPU buffers (#63 step 2; technique 7)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** #63 "Mesh GPU cache: draw normals as lines on a cached mesh".

**Files:**
- Modify: `include/ccPointCloudGLCache.h` (`:44-51`), `src/ccPointCloudGLCache.cpp`
- Modify: `src/ccPointCloud.cpp` (`:4884-4887`, `:7526-7603`)
- Test: `test/TestNormalLines.cpp`

**Interfaces:**
- Consumes: Task 2 tests; Task 16 unused kinds.
- Produces:
  - `ccCloudBufferKind::NormalVector` (before `Count`): 3 floats per point, filled in parallel from the compressed normals; stamp `normalsStamp()`.
  - Lines from GPU: the cloud is on its cached path and `Position` and `NormalVector` are ready → the line program reads them.
  - Else today's RAM draw; no geometry shader → today's CPU loop.
  - Every point, no culling, no stride. `m_decompressedNormals` stays while the kind is resident.

- [ ] **Step 1: Write the failing tests** in `TestNormalLines.cpp` (T1, T3):
  - `gpuLinesEqualRamLinesCloud`; `gpuLinesEqualRamLinesMeshVertices` (0 differing pixels).
  - `changeOneNormalNextFrame` (through `normalsHaveChanged`); `changeLengthNextFrame`; `changeColourNextFrame` (T4).
  - `refusedCloudDrawsLinesFromRam` (equal picture).
  - `programRefusedUsesCpuLoop` (equal picture).
  - `normalVectorKindBuiltOnlyWithLines`.
- [ ] **Step 2: Run** `-R TestNormalLines`. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `-R TestNormalLines`, `-R TestCloud`. Expected: PASS.
- [ ] **Step 5: Break and restore** each new test once.
- [ ] **Step 6: Measure** (M1, M2): a cloud and a mesh of 10M vertices, `normals=1`, RAM against GPU.
- [ ] **Step 7: Owner check:** NVIDIA RTX 4090, a real mesh, no shader error in the console.
- [ ] **Step 8: Commit** `perf: normal lines draw from GPU buffers (#63)`.

---

### Task 18: Cheaper draw per mesh (#59 stage 6a; technique 6)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** #59 "Mesh GPU cache: measure scenes with many small meshes".

**Files:**
- Modify: `src/ccGenericMesh.cpp` (`:1104` program bind; `prepareCachedDraw`)
- Modify: the live GL buffer counter home (builder's choice; generic: `include/ccGLBufferSlot.h` or beside it)
- Test: `test/TestMeshCachedDraw.cpp`, `test/TestMeshCulling.cpp`

**Interfaces:**
- Consumes: Task 3 (#116); Task 12 (a small mesh is one block).
- Produces:
  - `static std::uint64_t ccGLBufferSlot::LiveBufferCount();` (or the builder's home; name it in the report).
  - The program bind is skipped when the last bound program and attributes are the same (outside the attribute push and pop). A skip that changes a pixel is not done.

- [ ] **Step 1: Write the failing tests:**
  - `TestMeshCachedDraw::smallMeshesPinLiveBufferCount`: N planes → `LiveBufferCount()` grows by the expected count per plane.
  - `TestMeshCulling::smallMeshOutOfViewNoDrawCall`.
  - `TestMeshCachedDraw::manySmallMeshesCacheOnOffEqual`: 64 planes, 0 differing pixels.
- [ ] **Step 2: Run** `-R TestMeshCachedDraw`, `-R TestMeshCulling`. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the two, then `-R TestMesh`, `-R TestGLResidencyCost`. Expected: PASS; residency cost flat at 1000 and 4000.
- [ ] **Step 5: Break and restore** each new test once.
- [ ] **Step 6: Commit** `perf: a cheaper cached draw per mesh (#59)`.

---

### Task 19: 30,000 small meshes, the 10 ms gate (#59 measurement)

**Model:** implementer sonnet; reviewer sonnet.
**Ticket:** #59 "Mesh GPU cache: measure scenes with many small meshes".

- [ ] **Step 1: Measure** (M1, M2): `scene=planes count=30000`, T1 view, still and moving.
  - Values: frame time, draw calls, buffer objects, reserved bytes.
  - Configurations: cache off; cache on; after Task 18; panel open and closed.
- [ ] **Step 2: Record** in `measurements.md`. If the panel is slow with 30,000 rows, report it (the controller files "GPU memory panel: 30,000 rows").
- [ ] **Step 3: Gate.** Configuration: cache on, panel closed, still and moving.
  - Both medians at most 10 ms: the gate passes. Skip Task 20. Report.
  - Either median above 10 ms: the gate fails. Go to Task 20.

---

### Task 20 (only when the gate of Task 19 fails): Batch of small meshes (#59 stage 6b)

**Model:** implementer opus; reviewer sonnet.
**Ticket:** #59 "Mesh GPU cache: measure scenes with many small meshes".

**Files:**
- Create: `include/ccMeshBatch.h`, `src/ccMeshBatch.cpp` (generic arena and state groups)
- Modify: `src/ccGenericMesh.cpp`, `libs/qCC_glWindow/src/ccGLWindowInterface.cpp` (draw the batches after the scene)
- Modify: `include/ccGLMemoryBudget.h`, `src/ccGLMemoryBudget.cpp` (arena accounting per member)
- Create: `test/TestMeshBatch.cpp`; Modify: `test/CMakeLists.txt`

**Interfaces:**
- Produces:
  - One batch set per window. A small mesh (at most 1,024 triangles) adds itself in its draw.
  - State group: program attributes, material, light, stipple, no texture, opaque.
  - Not batched: entity picking, a selected mesh, a blended mesh, a textured mesh.
  - A mesh with its own GL transformation: vertices moved on the CPU; the matrix is a stamp.
  - Arena: each member's bytes stay a holder of its own family; whole or not at all; an evicted member leaves at once; the arena grows in steps and shrinks only at a compaction.

- [ ] **Step 1: Write the failing tests** in `TestMeshBatch.cpp` (T1, T3):
  - `batchedEqualsUnbatchedR1`; `batchedEqualsUnbatchedR2`.
  - `memberChangeNextFrame`; `hiddenMemberLeavesBatch`.
  - `pickingSameEntity`.
  - `evictOneMemberOthersStay`: `inUse() <= limit()`.
- [ ] **Step 2: Run** `-R TestMeshBatch`. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `-R TestMeshBatch`, `-R TestMesh`, `-R TestGLResidencyCost`. Expected: PASS.
- [ ] **Step 5: Break and restore** each new test once.
- [ ] **Step 6: Measure** the 30,000 plane scene after 6b.
- [ ] **Step 7: Commit** `perf: small meshes of one state draw in one batch (#59)`.

---

## Spec gaps found while planning
- G1. Task 11: the spec files "Mesh culling: sort triangles by space" when the skipped share is "poor"; no threshold is given. The controller asks the owner.
- G2. Task 16: an unused kind is "not asked in the last ended paint in which the family drew". A family drawn in two views with different kinds (wire in one view only) can trim and rebuild each paint. The owner rules before Task 16 Step 2.
- G3. T1 names `FitViewToObjects`; `qCC_db` offscreen tests have no window. The plan maps T1 to `RenderWithViewRule` (Global Constraints).

## Glossary
- **Break and restore**: make the product code wrong on purpose, see the new test FAIL, then restore; ctest shows no per-case lines, so this proves the test runs.
- **`RenderWithViewRule`**: the harness draw that fits the view on the box and checks the view rule; the T1 form for offscreen tests.
- **`CC_NO_SHADER`**: a draw flag that forces the `glBegin` fallback; the R1 reference picture.
- **Optional reserve**: a reserve that takes only free room and never names eviction targets; serves B5.
- **Pinned holder**: see the spec glossary; `setPinned` makes one.
- **`measurements.md`**: `.superpowers/sdd/mesh-acceleration/measurements.md`; the before and after lines of every measurement.
