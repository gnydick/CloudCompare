# GPU memory budget for every object, with priority per object — Implementation Plan (#112)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** One GPU memory budget covers every cloud and mesh buffer; each object has a priority High / Normal / Low; a main-screen panel shows and edits it.

**Architecture:**
- A generic class `ccGLMemoryResidency` (libs/qCC_db) holds the budget and a list of holders (rank = priority, then last drawn frame).
- Each GPU cache holds one `ccGLMemoryReservation`, registered with the residency; a reserve that does not fit names eviction targets that release at their next draw.
- The cloud cache, the old cloud `vboSet` and the two mesh caches reserve through it; a refused object draws from RAM.

**Tech Stack:** C++17, Qt 6.11 (Widgets, OpenGL, Test), MSVC, CMake presets.

**Spec:** `docs/superpowers/specs/2026-11-28-gpu-memory-qos-design.md`

## Global Constraints
- Ticket: #112 (GPU memory budget: small clouds that do not fit still use video memory outside the budget). Name it in every commit.
- Priority levels: High, Normal (default), Low. Eviction order: Low, then Normal, then High; least recently drawn first within a level.
- A holder drawn in the current frame is never an eviction target.
- A reserve that names targets takes no bytes in that frame; the asker retries at its next draw.
- No rebuild in the frame of an eviction or a priority change: freeing memory only releases buffers.
- All-or-none residency per object (#71 ruling). An object without its buffers draws from RAM and never disappears.
- Metadata key of the priority: `gpuPriority` (int 0 = Low, 1 = Normal, 2 = High). Any other value reads as Normal.
- Focus on selection: key `gpuFocusSelection`, group `OpenGL`, default off.
- The budget setting keeps key `cloudGPUBudget`; its label becomes "GPU memory budget".
- Panel title: "GPU memory". Shown or hidden from the Display menu; its visibility persists.
- No new external dependency. Commit with explicit paths: `git commit -m "<msg>" -- <paths>`; a new file needs `git add -- <file>` first. Never `git add -A`, never `--no-verify`.
- Build: `cmd //c "M:\claude-tmp\env.bat cmake --build --preset win-release"` (the CloudCompare.exe deployqt post-link failure is ticket #39: ignore it).
- Tests: `cmd //c "M:\claude-tmp\env.bat ctest --preset win-release -R <TestName>"`. Never `ctest --test-dir`.
- GL draw tests: the objects are centered on the view pivot and the view is zoomed out to hold them (use `ViewFitHelpers.h`).
- The agent never spawns agents.

## Review Focus
1. Two visible Normal objects that fit alone but not together: residency stays stable, no eviction every frame. Pinned in Task 1 (`noThrashBetweenTwoVisibleHolders`).
2. An object deleted while it holds bytes or is a target: the holder leaves the list, the bytes go back once. Pinned in Task 1 (`destroyedTargetLeavesList`).
3. A total below one object's size: that object is refused; no other object is evicted for nothing. Pinned in Task 1 (`noTargetsWhenEvictionCannotMakeItFit`).
4. A BIN file with a bad `gpuPriority` value (a string, 7, -1): reads as Normal. Pinned in Task 6 (`badPriorityReadsNormal`).
5. The total raised (or set back to Automatic) while objects draw from RAM: they come back with no user action. Pinned in Task 2 (`raisedLimitMakesRefusedCloudResident`).

---

### Task 1: `ccGLMemoryResidency`, the generic holder list

**Model:** opus.

**Files:**
- Create: `libs/qCC_db/include/ccGLMemoryResidency.h`, `libs/qCC_db/src/ccGLMemoryResidency.cpp`
- Modify: `libs/qCC_db/include/ccGLMemoryBudget.h`, `libs/qCC_db/src/ccGLMemoryBudget.cpp`, `libs/qCC_db/CMakeLists.txt` (or its source list)
- Modify: every caller of `ccCloudGLMemoryBudget()` (27 hits: `grep -rn ccCloudGLMemoryBudget libs qCC`)
- Test: `libs/qCC_db/test/TestGLMemoryResidency.cpp` (new, no GL), `libs/qCC_db/test/TestGLMemoryBudget.cpp`, `libs/qCC_db/test/CMakeLists.txt`

**Interfaces:**
- Produces (in `ccGLMemoryResidency.h`):
  - `enum class ccGLPriority : std::uint8_t { Low = 0, Normal = 1, High = 2 };`
  - `enum class ccGLReserveResult { Taken, Evicting, Refused };`
  - `class ccGLMemoryResidency` with:
    - `ccGLMemoryBudget& budget();` and `const` overload
    - `void beginFrame();` (frame counter +1) and `std::uint64_t frame() const;`
    - `void setFocusSelection(bool on);` and `bool focusSelection() const;`
    - `void trimToLimit();` marks targets, lowest rank first, until `inUse() - bytes of marked targets <= limit()`
    - `void releaseUndrawn();` calls the `onEvict` callback of each target not drawn in the current frame
    - `struct HolderInfo { std::uint64_t ownerId; std::uint64_t bytes; std::uint64_t refusedBytes; ccGLPriority priority; ccGLPriority effective; bool evictRequested; };`
    - `std::vector<HolderInfo> snapshot() const;`
  - `ccGLMemoryReservation` changes:
    - constructor `explicit ccGLMemoryReservation(ccGLMemoryResidency& residency, std::uint64_t ownerId);` (registers; the destructor deregisters and gives back)
    - `void markDrawn(ccGLPriority priority, bool selected);` stores the current frame, the priority and the selected flag
    - `[[nodiscard]] ccGLReserveResult reserveFor(std::uint64_t bytes);` the resize to `bytes` through the rank rule
    - `bool canFit(std::uint64_t bytes) const;` true when the room fits, or when enough targets exist (no side effect)
    - `bool evictRequested() const;` and `void clear();` (clear also drops the request)
    - `void setOnEvict(std::function<void()> release);` the owner's release of all its buffers (no GL call needed, or the caller's context is current); a holder with none set is skipped by `releaseUndrawn`
    - `resize`, `bytes`, `generationChanged` stay; `renew` is removed (Ruling: `trimToLimit` replaces it)
  - `QCC_DB_LIB_API ccGLMemoryResidency& ccGLProcessMemoryResidency();` replaces `ccCloudGLMemoryBudget()` (callers use `.budget()`).

- [ ] **Step 1: Write the failing tests in `TestGLMemoryResidency.cpp`** (each builds a local residency with a small limit, e.g. 100 bytes)
  - `takenWhenItFits`: limit 100, A asks 60 → `Taken`, `inUse()==60`.
  - `lowerLevelIsEvictedFirst`: Low L (40), Normal N (40) resident, drawn in frame 1; frame 2, High H asks 50 → `Evicting`; `L.evictRequested()`, not N; `inUse()==80` (nothing taken).
  - `leastRecentlyDrawnFirstWithinLevel`: two Normal holders drawn in frames 1 and 2; frame 3, a Normal asker → the one of frame 1 is the target.
  - `highNeverEvictsMoreRecentHigh`: High drawn in the current frame is not a target of a High asker → `Refused`.
  - `noTargetsWhenEvictionCannotMakeItFit`: limit 100, Low 30 resident, High asks 150 → `Refused`; no `evictRequested()`.
  - `refusedRecordsWantedBytes`: after `Refused`, `snapshot()` shows `refusedBytes==150` for the asker; a later `Taken` sets it to 0.
  - `lowerLimitTrimsByRank`: Low 40 + High 40 resident, `setLimit(50)` then `trimToLimit()` → Low is a target, High is not.
  - `priorityChangeLetsRefusedHolderEvict`: Normal A (60) resident, Normal B refused (60); B `markDrawn(High, false)` next frame → `B.canFit(60)` true, `B.reserveFor(60)==Evicting`, A is a target.
  - `focusRaisesSelectedHolder`: B (High, not selected) resident, drawn last frame; A (Normal, selected) asks for more than the room. Focus off → `Refused`, B not a target. Focus on → A ranks High, B is a target by recency → `Evicting`.
  - `noThrashBetweenTwoVisibleHolders`: A and B (Normal, 60 each, limit 100) both `markDrawn` each frame in order A, B for 10 frames, each releasing when `evictRequested()` and asking when `canFit`; count of evictions over the 10 frames `<= 1`.
  - `destroyedTargetLeavesList`: a target destroyed before release → `inUse()` drops by its bytes; `snapshot()` no longer lists it; the asker then gets `Taken`.
  - `releaseUndrawnCallsOnlyUndrawnTargets`: two targets, one drawn this frame → the callback runs once, for the other.
  - `snapshotListsOwnerIds`: ownerId, bytes, priority and effective priority are reported.

- [ ] **Step 2: Build and run; expect compile failure** — `ctest --preset win-release -R TestGLMemoryResidency` (the target does not build).

- [ ] **Step 3: Implement** in `ccGLMemoryResidency.h/.cpp` and the reservation in `ccGLMemoryBudget.h/.cpp`.
  - Rank of a holder: (effective priority, last drawn frame); effective = High when focus is on and the holder is selected, else its priority.
  - Targets of an asker: resident holders (bytes > 0, not the asker, not drawn in the current frame) of lower rank, sorted lowest rank first, taken until `room() + their bytes >= asked growth`. Not enough → none are marked.
  - The holder list is a `std::vector` of pointers; no lock (GUI thread only, as today).
  - Update `TestGLMemoryBudget.cpp` for the new constructor and the removed `renew`.

- [ ] **Step 4: Rename the callers** of `ccCloudGLMemoryBudget()` to `ccGLProcessMemoryResidency().budget()`; give the cloud cache reservation `ownerId = owner.getUniqueID()`. Behavior stays the same in this task (the cloud cache still uses `resize`).

- [ ] **Step 5: Run** `ctest --preset win-release -R "TestGLMemoryResidency|TestGLMemoryBudget|TestCloudBudget|TestCloudLargeBuffer|TestCloudGLCache"` — all PASS.

- [ ] **Step 6: Commit** `feat: generic GPU memory residency with priority per holder (#112)` with the explicit paths.

---

### Task 2: the cloud cache reserves through the residency

**Model:** opus.

**Files:**
- Modify: `libs/qCC_db/include/ccPointCloudGLCache.h`, `libs/qCC_db/src/ccPointCloudGLCache.cpp`, `libs/qCC_db/src/ccPointCloud.cpp` (draw path near lines 4225-4330)
- Test: `libs/qCC_db/test/TestCloudBudget.cpp`

**Interfaces:**
- Consumes: Task 1 (`reserveFor`, `canFit`, `markDrawn`, `evictRequested`, `ccGLProcessMemoryResidency`).
- Produces:
  - `ccCloudCachePrepare::Evicting` (new value): targets are named; nothing built; the frame draws not resident.
  - `ccPointCloudGLCache::markDrawn(ccGLPriority priority, bool selected)` forwards to the reservation.
  - `bool ccPointCloudGLCache::evictIfRequested();` releases every buffer when the reservation has a request; returns true when it released. No GL call.
  - Priority source in this task: `ccGLPriorityOf(*this)` and `isSelected()`.
  - Create `libs/qCC_db/include/ccGLObjectPriority.h`, `libs/qCC_db/src/ccGLObjectPriority.cpp` (moved here from Task 6 by the pre-flight ruling: Tasks 2-4 need it to test High vs Low):
    - `QCC_DB_LIB_API ccGLPriority ccGLPriorityOf(const ccHObject& object);` reads metadata `gpuPriority`; missing or bad → Normal.
    - `QCC_DB_LIB_API void ccSetGLPriority(ccHObject& object, ccGLPriority priority);` writes the int; Normal removes the key (Ruling: a default object stays as before in its BIN file).

- [ ] **Step 0: Write the failing tests in `libs/qCC_db/test/TestGLObjectPriority.cpp`** (new, no GL): `defaultIsNormal`; `setAndRead` for each level; `normalRemovesKey`; `badPriorityReadsNormal` with values `"High"`, `7`, `-1`, `2.5` → Normal. Implement the helpers; run `-R TestGLObjectPriority` → PASS.

- [ ] **Step 1: Write the failing GL tests in `TestCloudBudget.cpp`** (view rule applies)
  - `higherPriorityCloudEvictsLowerAtItsNextDraw`: two clouds, each fits alone, not both. Draw A (Low), next frame draw B (High): B not resident in that frame, A has a request; next frame A draws not resident (`vboSize()==0`, cache bytes 0) and B builds and is resident.
  - `evictionFrameBuildsNothing`: in the frame where B gets `Evicting`, the build counters of B do not change.
  - `raisedLimitMakesRefusedCloudResident`: a refused cloud; raise the limit; the next draw is resident with no other change.
  - `lowerLimitTrimsByRankNotByDrawOrder`: Low and High resident; lower the limit to hold one; after one frame the High cloud stays resident whatever the draw order.
  - The existing `TestCloudBudget` cases stay green.

- [ ] **Step 2: Run; expect FAIL.**

- [ ] **Step 3: Implement.**
  - At each draw of a cloud with a cache: `markDrawn`, then `evictIfRequested()` (released → this frame is not resident, as `budgetRefused`).
  - In `prepare`, the peak reserve uses `reserveFor`: `Evicting` and `Refused` both build nothing and release every buffer; `Refused` sets the failed mark as today; `Evicting` sets no mark.
  - The retry rule of the mark: the mark clears when `canFit(retryBytes)` is true (it replaces the plain room check).
  - `keepWithinBudget()`: on `generationChanged()` the cache no longer calls `renew`; the window calls `trimToLimit()` (Task 5) and the request is served by `evictIfRequested()`. Until Task 5, call `trimToLimit()` from `ccGLMemoryBudget::setLimit` callers in the tests.
  - The log line of a refused cloud keeps the `[Cloud GPU cache]` prefix; an `Evicting` result logs nothing.

- [ ] **Step 4: Run** `ctest --preset win-release -R "TestCloudBudget|TestCloudGLCache|TestCloudCachedDraw|TestCloudLODCachedDraw|TestCloudLargeBuffer"` — all PASS.

- [ ] **Step 5: Commit** `feat: cloud cache reserves by priority, eviction at the next draw (#112)`.

---

### Task 3: the old cloud `vboSet` counts in the budget (closes the gap of #112)

**Model:** opus.

**Files:**
- Modify: `libs/qCC_db/include/ccPointCloud.h` (member next to `m_vboManager`), `libs/qCC_db/src/ccPointCloud.cpp` (`updateVBOs` near line 6561, `releaseVBOs`, the draw path near line 4280)
- Test: `libs/qCC_db/test/TestCloudBudget.cpp`

**Interfaces:**
- Consumes: Task 1, Task 2 (`markDrawn` pattern, `Evicting` handling).
- Produces:
  - `ccPointCloud` member `ccGLMemoryReservation m_vboReservation` (ownerId = `getUniqueID()`); its bytes are always `vboSize()` outside `updateVBOs`.
  - `static std::uint64_t PlannedVBOBytes(unsigned pointCount, bool withColors, bool withNormals);` (file-local in ccPointCloud.cpp): the sum over `ccChunk` chunks of the bytes `VBO::init` allocates; a test checks it equals `vboSize()` after a build.

- [ ] **Step 1: Write the failing GL tests in `TestCloudBudget.cpp`**
  - `smallRefusedCloudHoldsNoVBOs`: a cloud at or below `minLODPointCount`, cache off (`CC_CLOUD_GL_CACHE` path off through `ccPointCloud::SetGLCacheEnabled(false)`), limit below its VBO bytes → after a draw `vboSize()==0` and `inUse() <= limit()`; the image is not empty (it draws from RAM).
  - `plannedVBOBytesMatchesBuild`: with room, after a draw `vboSize()==PlannedVBOBytes(...)` for colors on/off and normals on/off.
  - `vboReservationFollowsRelease`: `releaseVBOs()` returns the bytes; `inUse()` drops to the cache-free value.
  - `vboEvictedForHigherPriority`: as Task 2's eviction test, with the cache off.

- [ ] **Step 2: Run; expect FAIL.**

- [ ] **Step 3: Implement.**
  - Before the init loop of `updateVBOs`: `reserveFor(PlannedVBOBytes(...))`. `Evicting` or `Refused` → no VBO built, existing VBOs released, return false; the draw then uses client arrays from RAM.
  - A refused small cloud does not enter `vboSet::FAILED` (FAILED stays for GL allocation failures); it retries when `canFit` is true.
  - Above `minLODPointCount`, a refusal makes the cloud not resident: the bounded Task 17 path (`notResident`) also takes `vboRefused`.
  - `releaseVBOs()` clears the reservation. Each draw calls `m_vboReservation.markDrawn(...)` and serves `evictRequested()` by `releaseVBOs()`.
  - The cache and the VBOs still never both hold buffers.

- [ ] **Step 4: Run** `ctest --preset win-release -R "TestCloud"` — all PASS.

- [ ] **Step 5: Commit** `fix: old cloud VBOs count in the GPU memory budget (#112)` (a correctness fix: its own commit).

---

### Task 4: the mesh caches count in the budget

**Model:** opus.

**Files:**
- Modify: `libs/qCC_db/include/ccMeshGLCache.h`, `libs/qCC_db/src/ccMeshGLCache.cpp` (`ccMeshCacheCore::buildStale`), `libs/qCC_db/src/ccGenericMesh.cpp` (cached draw, lines ~500-700)
- Test: `libs/qCC_db/test/TestMeshGLCache.cpp`, `libs/qCC_db/test/TestMeshCachedDraw.cpp`, `libs/qCC_db/test/TestSubMeshCachedDraw.cpp`

**Interfaces:**
- Consumes: Task 1.
- Produces:
  - `ccMeshCachePrepare::BudgetRefused` (new value): nothing built, every slot of this cache object released, no failed mark.
  - `ccMeshCacheCore` holds `ccGLMemoryReservation m_reservation`; its bytes equal the sum of `entryCount * bytesPerEntry` of the built slots outside `buildStale`.
  - `ccMeshVertexCache::markDrawn(ccGLPriority, bool)`, `ccMeshIndexCache::markDrawn(ccGLPriority, bool)`, and `bool evictIfRequested()` on both (releases all, no GL call).
  - ownerId: the vertex cache uses its `ccMesh`; the index cache uses its own mesh or sub-mesh.

- [ ] **Step 1: Write the failing GL tests**
  - `TestMeshCachedDraw::refusedMeshDrawsUncachedSameImage`: limit below the mesh cache bytes → `prepare` gives `BudgetRefused`; the image equals the image of the uncached path (`SetGLCacheEnabled(false)`) pixel for pixel; `inUse() <= limit()`.
  - `TestMeshGLCache::reservationMatchesBuiltSlots`: after a build, the reservation bytes equal the planned bytes of the built slots; `releaseAll()` gives them back.
  - `TestMeshCachedDraw::meshEvictedForHigherPriorityCloud`: a mesh (Normal) resident; a cloud (High) asks; next frame the mesh draws uncached, the cloud builds.
  - `TestSubMeshCachedDraw::refusedSubMeshDrawsUncached`: a sub-mesh refused → draws uncached; the parent's vertex cache is not released for it.

- [ ] **Step 2: Run; expect FAIL.**

- [ ] **Step 3: Implement.**
  - `buildStale` reserves the peak first (bytes held after it, plus the old copy of each stale slot it rebuilds), like the cloud cache; refused → `BudgetRefused`.
  - In the cached draw: call `markDrawn` and `evictIfRequested()` on both caches before `prepare`; a `BudgetRefused` from the index cache releases this mesh's index cache; from the vertex cache, it also releases the index cache of this draw; then the uncached path draws.
  - One log line per refusal episode: `[Mesh GPU cache] <name>: <asked> bytes refused (budget <limit>, <inUse> in use)`; no line for an eviction.

- [ ] **Step 4: Run** `ctest --preset win-release -R "TestMesh|TestSubMesh"` — all PASS.

- [ ] **Step 5: Commit** `feat: mesh caches count in the GPU memory budget (#112)`.

---

### Task 5: frame hooks in the window, settings and the hidden-object release

**Model:** sonnet.

**Files:**
- Modify: `libs/qCC_glWindow/src/ccGLWindowInterface.cpp` (near line 5380, `draw3D`), `libs/qCC_glWindow/include/ccGuiParameters.h`, `libs/qCC_glWindow/src/ccGuiParameters.cpp`
- Modify: `libs/CCAppCommon/src/ccDisplaySettingsDlg.cpp`, its `.ui` file
- Test: `libs/CCAppCommon/test/TestDisplaySettingsDlg.cpp`, `libs/qCC_db/test/TestCloudBudget.cpp`

**Interfaces:**
- Consumes: Tasks 1-4.
- Produces:
  - `ccGui::ParamStruct::gpuFocusSelection` (bool, default false; key `gpuFocusSelection`, group `OpenGL`).
  - Per paint, in `draw3D`: `ccGLProcessMemoryResidency().beginFrame()`, `setFocusSelection(params.gpuFocusSelection)`, then `ApplyCloudGPUBudget` (which now calls `trimToLimit()` after a lower limit), then the draw, then `releaseUndrawn()` with the window context current.
  - Each owner calls `setOnEvict` (Task 1) once: cloud cache `releaseBuffers`; old VBOs `releaseVBOs`; mesh caches `releaseAll`.
  - The old VBOs of a cloud whose display is another window: released at their next draw instead (Ruling: no context switch in another window's paint).

- [ ] **Step 1: Write the failing tests**
  - `TestCloudBudget::hiddenTargetReleasesAtOnce`: A (Low) resident then hidden; B (High) asks → A has a request; after `releaseUndrawn`, A holds 0 bytes; next frame B builds.
  - `TestDisplaySettingsDlg::focusSelectionDefaultOff`: `ParamStruct().gpuFocusSelection == false`.
  - `TestDisplaySettingsDlg::focusSelectionPersists`: true → save → load → true; `QSettings` group `OpenGL` key `gpuFocusSelection` is true.
  - `TestDisplaySettingsDlg::dialogAppliesFocusSelection`: the check box (objectName `gpuFocusSelectionCheckBox`) → Apply → `Parameters().gpuFocusSelection`.
  - `TestDisplaySettingsDlg::budgetLabelIsGeneric`: the label of the budget row reads `GPU memory budget`.

- [ ] **Step 2: Run; expect FAIL.**

- [ ] **Step 3: Implement** the hooks, the parameter, the check box ("Focus GPU memory on the selection") and the label.

- [ ] **Step 4: Run** `ctest --preset win-release -R "TestDisplaySettingsDlg|TestCloudBudget|TestMesh"` — all PASS.

- [ ] **Step 5: Commit** `feat: per-frame residency hooks, focus on selection setting (#112)`.

---

### Task 6: the priority of an object

**Model:** sonnet.

**Files:**
- (The helpers `ccGLPriorityOf` / `ccSetGLPriority` exist from Task 2.)
- Modify: `qCC/db_tree/ccPropertiesTreeDelegate.h/.cpp` (new `OBJECT_GPU_PRIORITY` combo row "GPU priority" for clouds and meshes), `qCC/db_tree/ccDBRoot.cpp` (context menu "GPU priority" with three checkable actions)
- Test: `libs/qCC_db/test/TestGLObjectPriority.cpp` (from Task 2)

**Interfaces:**
- Consumes: Task 1 (`ccGLPriority`), Task 2 (`ccGLPriorityOf`, `ccSetGLPriority`).

- [ ] **Step 1: Write the failing test in `TestGLObjectPriority.cpp`**
  - `priorityRoundTripsThroughBin`: a cloud and a mesh set High and Low, saved to a BIN in a `QTemporaryDir` and loaded back → the same levels.

- [ ] **Step 2: Run; expect FAIL or PASS** (metadata may already round-trip; a PASS is recorded in the report as a pin, not a defect).

- [ ] **Step 3: Implement** the Properties row and the context menu (each calls `ccSetGLPriority` then redraws). Ruling: the row and the menu have no unit test; the panel test (Task 7) and the owner check cover the edit path.

- [ ] **Step 4: Run** `ctest --preset win-release -R "TestGLObjectPriority|TestCloudBudget|TestMesh"` — all PASS; build the app target with no error.

- [ ] **Step 5: Commit** `feat: GPU priority per object, saved with the object (#112)`.

---

### Task 7: the "GPU memory" panel

**Model:** sonnet.

**Files:**
- Create: `libs/CCAppCommon/include/ccGPUMemoryPanel.h`, `libs/CCAppCommon/src/ccGPUMemoryPanel.cpp`
- Modify: `libs/CCAppCommon/CMakeLists.txt`, `qCC/mainwindow.h/.cpp` (a `QDockWidget` with objectName `DockableGPUMemory` holding the panel; its `toggleViewAction()` titled "GPU memory" in `menuDisplay`)
- Test: `libs/CCAppCommon/test/TestGPUMemoryPanel.cpp` (new), `libs/CCAppCommon/test/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 1 (`snapshot()`), Task 5 (`gpuFocusSelection`), Task 6 (`ccGLPriorityOf`, `ccSetGLPriority`).
- Produces:
  - `class ccGPUMemoryPanel : public QWidget` with constructor `ccGPUMemoryPanel(std::function<ccHObject*(unsigned uniqueID)> lookup, QWidget* parent = nullptr);`
  - `void refresh();` rebuilds the rows from `snapshot()`; a `QTimer` calls it every 500 ms only while the panel is visible.
  - Signal `void priorityChanged();` (MainWindow connects it to a redraw of the views).
  - Rows grouped by ownerId: columns "Object", "VRAM", "State" (`Resident` / `From RAM`), "Priority" (combo High / Normal / Low). Header line: total and bytes in use. The focus check box (objectName `gpuFocusSelectionCheckBox`).
  - Visibility persists through the existing `saveState()` / `restoreState()` of the main window (the dock has an objectName).

- [ ] **Step 1: Write the failing tests in `TestGPUMemoryPanel.cpp`** (no GL: reservations with `resize` on a local residency are enough; use `ccGLProcessMemoryResidency()` with the test's own holders and clear them in `cleanup`)
  - `listsOneRowPerObject`: two holders of one ownerId and one of another → 2 rows; VRAM is the sum.
  - `stateShowsFromRamForRefused`: a holder with `refusedBytes > 0` and 0 bytes → "From RAM".
  - `editingPriorityWritesObject`: set the combo of a row to High → `ccGLPriorityOf(entity)==High` and `priorityChanged` emitted once.
  - `focusCheckBoxPersists`: toggle → `ccGui::Parameters().gpuFocusSelection` changes and is saved.
  - `unknownOwnerIsSkipped`: a lookup that returns nullptr → no row, no crash.

- [ ] **Step 2: Run; expect FAIL.**

- [ ] **Step 3: Implement** the panel, then the dock and the Display menu entry in MainWindow.

- [ ] **Step 4: Run** `ctest --preset win-release -R "TestGPUMemoryPanel|TestDisplaySettingsDlg"` — all PASS; build the app (`cmake --build build/app`), no error.

- [ ] **Step 5: Commit** `feat: GPU memory panel with priority per object (#112)`.

---

## Owner check (after Task 7)
- Two large clouds and a large mesh; a small total.
- Set one cloud High: it keeps full detail while rotating; the others draw from RAM.
- Turn focus on; select the other cloud: the detail moves to it.
- The panel shows the VRAM, the state and the priority of each object.
