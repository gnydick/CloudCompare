# GPU memory budget for every object, with priority per object — Implementation Plan (#112)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** One GPU memory budget covers every cloud and mesh buffer; each object has its own place in one priority list; a main-screen panel shows the list and reorders it.

**Architecture:**
- A generic class `ccGLMemoryResidency` (libs/qCC_db) holds the budget and a list of holders (rank = priority, then last drawn frame).
- Each GPU cache holds one `ccGLMemoryReservation`, registered with the residency; a reserve that does not fit names eviction targets that release at their next draw.
- The cloud cache, the old cloud `vboSet` and the two mesh caches reserve through it; a refused object draws from RAM.

**Tech Stack:** C++17, Qt 6.11 (Widgets, OpenGL, Test), MSVC, CMake presets.

**Spec:** `docs/superpowers/specs/2026-11-28-gpu-memory-qos-design.md`

## Global Constraints
- Ticket: #112 (GPU memory budget: small clouds that do not fit still use video memory outside the budget). Name it in every commit.
- **Owner change 2026-11-28 ("don't allow matching priorities" → "Ordered list"):** from Task 2b on, each object has a unique rank in one ordered list (smaller = more important); eviction goes from the largest rank; draw order never decides. Tasks 1-2 were built with levels; Task 2b converts them. In Tasks 3-7, read "High" as "placed above" and "Low" as "placed below"; `ccGLPriority` means the rank of Task 2b.
- (Tasks 1-2 only) Priority levels: High, Normal (default), Low. Eviction order: Low, then Normal, then High; least recently drawn first within a level.
- (Tasks 1-2 only; removed by Task 2b) A holder drawn in the current frame is never an eviction target.
- A reserve that names targets takes no bytes in that frame; the asker retries at its next draw.
- No rebuild in the frame of an eviction or a priority change: freeing memory only releases buffers.
- All-or-none residency per object (#71 ruling). An object without its buffers draws from RAM and never disappears.
- Metadata key of the rank (from Task 2b): `gpuRank` (qlonglong). Missing or not an integer → the object gets the bottom place at its first draw. (`gpuPriority` of Tasks 1-2 is removed in Task 2b.)
- Focus on selection: key `gpuFocusSelection`, group `OpenGL`, default off.
- The budget setting keeps key `cloudGPUBudget`; its label becomes "GPU memory budget".
- Panel title: "GPU memory". Shown or hidden from the Display menu; its visibility persists.
- No new external dependency. Commit with explicit paths: `git commit -m "<msg>" -- <paths>`; a new file needs `git add -- <file>` first. Never `git add -A`, never `--no-verify`.
- Build: `cmd //c "M:\claude-tmp\env.bat cmake --build --preset win-release"` (the CloudCompare.exe deployqt post-link failure is ticket #39: ignore it).
- Tests: `cmd //c "M:\claude-tmp\env.bat ctest --preset win-release -R <TestName>"`. Never `ctest --test-dir`.
- GL draw tests: the objects are centered on the view pivot and the view is zoomed out to hold them (use `ViewFitHelpers.h`).
- The agent never spawns agents.

## Review Focus
1. Two visible objects that fit alone but not together: the one placed higher wins whatever the draw order, and it stays stable. Pinned in Task 2b (`drawOrderDoesNotPickWinner`).
2. An object deleted while it holds bytes or is a target: the holder leaves the list, the bytes go back once. Pinned in Task 1 (`destroyedTargetLeavesList`).
3. A total below one object's size: that object is refused; no other object is evicted for nothing. Pinned in Task 1 (`noTargetsWhenEvictionCannotMakeItFit`).
4. A BIN file with a bad `gpuRank` value (a string, 2.5), or two loaded files with the same rank: the object gets the bottom place; no two objects share a rank. Pinned in Task 2b (`badRankGetsBottom`, `duplicateRankMovesLaterToBottom`).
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

### Task 2b: one ordered priority list replaces the levels (owner change)

**Model:** opus.

**Files:**
- Modify: `libs/qCC_db/include/ccGLMemoryResidency.h`, `libs/qCC_db/src/ccGLMemoryResidency.cpp`, `libs/qCC_db/include/ccGLMemoryBudget.h`, `libs/qCC_db/src/ccGLMemoryBudget.cpp`
- Modify: `libs/qCC_db/include/ccGLObjectPriority.h`, `libs/qCC_db/src/ccGLObjectPriority.cpp`, the cloud cache callers of Task 2
- Test: `libs/qCC_db/test/TestGLMemoryResidency.cpp`, `libs/qCC_db/test/TestGLObjectPriority.cpp`, `libs/qCC_db/test/TestCloudBudget.cpp`

**Interfaces:**
- Consumes: Tasks 1-2.
- Produces (replacing the levels):
  - `ccGLPriority` is removed. A holder has `std::int64_t rank` (smaller = more important).
  - `void ccGLMemoryReservation::markDrawn(std::int64_t rank, bool selected);`
  - Order key of a holder: (0 when focus is on and it is selected, else 1; then rank). Targets of an asker: resident holders with a larger key, largest first, until the growth fits; not enough → none.
  - The drawn-now exclusion is removed from the target choice and from `trimToLimit` (spec: a target drawn earlier in the frame is still a target).
  - `releaseUndrawn()` is renamed `releaseRequested()`: at the end of the paint it calls `onEvict` of every holder whose request is still open (Ruling 4 clears requests at `beginFrame`, so an open request must be served in its frame).
  - `std::int64_t ccGLMemoryResidency::bottomRank() const;` one more than the largest rank seen by `markDrawn` or `noteRank`, 1 when none.
  - `bool ccGLMemoryResidency::rankTakenByOther(std::int64_t rank, std::uint64_t ownerId) const;` true when a holder of another owner with a smaller ownerId has that rank.
  - `HolderInfo`: `rank` and `focused` replace `priority` and `effective`.
  - In `ccGLObjectPriority.h` (replacing `ccGLPriorityOf` / `ccSetGLPriority`):
    - `QCC_DB_LIB_API std::int64_t ccGLRankOf(ccHObject& object, ccGLMemoryResidency& residency);` reads metadata `gpuRank`; missing, not an integer, or `rankTakenByOther` → writes and returns `bottomRank()`.
    - `QCC_DB_LIB_API void ccGLMoveToTop(ccHObject& object, ccGLMemoryResidency& residency);` (smallest rank seen minus 1) and `ccGLMoveToBottom(...)` (`bottomRank()`).
    - `QCC_DB_LIB_API void ccGLSetRankOrder(const std::vector<ccHObject*>& ordered);` writes ranks 1..n in that order.

- [ ] **Step 1: Rewrite the level tests as rank tests in `TestGLMemoryResidency.cpp`**
  - `largestRankIsEvictedFirst`, `askerNeverEvictsSmallerRank`, `noTargetsWhenEvictionCannotMakeItFit`, `lowerLimitTrimsByRank`, `reorderLetsRefusedHolderEvict`, `focusRaisesSelectedAboveAll` (a selected rank-5 holder with focus on evicts an unselected rank-1 holder).
  - `drawOrderDoesNotPickWinner`: A rank 1, B rank 2, 60 bytes each, limit 100. For draw order A,B and for B,A, over 5 frames each holder releases on `evictRequested()` and asks when `canFit`; at the end A holds 60, B holds 0, in both orders.
  - `targetDrawnEarlierInFrameIsStillTarget`: B (rank 2) drawn first in the frame, then A (rank 1) asks → B is a target; `releaseRequested()` releases B.
  - Remove the drawn-now tests of Task 1's fix round (the rule is gone); remove `leastRecentlyDrawnFirstWithinLevel` and `noThrashBetweenTwoVisibleHolders`.
- [ ] **Step 2: Rewrite `TestGLObjectPriority.cpp`:** `missingRankGetsBottom`; `badRankGetsBottom` (`"High"`, `2.5`); `duplicateRankMovesLaterToBottom` (two objects with rank 3, the larger unique ID gets `bottomRank()`); `moveToTopAndBottom`; `setRankOrderWritesOneToN`.
- [ ] **Step 3: Rewrite the Task 2 GL tests in `TestCloudBudget.cpp`** with ranks instead of levels; add `placedHigherCloudWinsWhateverDrawOrder` (two clouds, both draw orders).
- [ ] **Step 4: Run; expect FAIL** (compile errors are the RED for removed API).
- [ ] **Step 5: Implement** the rank, the helpers and the cloud cache callers (`markDrawn(ccGLRankOf(*this, residency), isSelected())`).
- [ ] **Step 6: Run** `ctest --preset win-release -R "TestGLMemoryResidency|TestGLObjectPriority|TestGLMemoryBudget|TestCloud"` — all PASS.
- [ ] **Step 7: Commit** `feat: one ordered GPU priority list, no two objects tie (#112)`.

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
- (The rank helpers exist from Task 2b.)
- Modify: `qCC/db_tree/ccDBRoot.cpp` (context menu of a cloud or mesh: "GPU priority" → "Move to top" / "Move to bottom"; no Properties row)
- Test: `libs/qCC_db/test/TestGLObjectPriority.cpp` (from Task 2b)

**Interfaces:**
- Consumes: Task 2b (`ccGLRankOf`, `ccGLMoveToTop`, `ccGLMoveToBottom`).

- [ ] **Step 1: Write the failing test in `TestGLObjectPriority.cpp`**
  - `rankRoundTripsThroughBin`: a cloud and a mesh with ranks 4 and 9, saved to a BIN in a `QTemporaryDir` and loaded back → the same ranks.

- [ ] **Step 2: Run; expect FAIL or PASS** (metadata may already round-trip; a PASS is recorded in the report as a pin, not a defect).

- [ ] **Step 3: Implement** the context menu (each action calls `ccGLMoveToTop` or `ccGLMoveToBottom` with `ccGLProcessMemoryResidency()`, then redraws). Ruling: the menu has no unit test; the panel test (Task 7) and the owner check cover the edit path.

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
- Consumes: Task 1 (`snapshot()`), Task 5 (`gpuFocusSelection`), Task 2b (`ccGLRankOf`, `ccGLSetRankOrder`, `HolderInfo::rank`).
- Produces:
  - `class ccGPUMemoryPanel : public QWidget` with constructor `ccGPUMemoryPanel(std::function<ccHObject*(unsigned uniqueID)> lookup, QWidget* parent = nullptr);`
  - `void refresh();` rebuilds the rows from `snapshot()`; a `QTimer` calls it every 500 ms only while the panel is visible.
  - Signal `void priorityChanged();` (MainWindow connects it to a redraw of the views).
  - Rows grouped by ownerId, sorted by rank: columns "#" (places 1..n, no gaps), "Object", "VRAM", "State" (`Resident` / `From RAM`). A `QTreeWidget` with `QAbstractItemView::InternalMove` (flat rows, no nesting); a drop calls `ccGLSetRankOrder` with the new row order and emits `priorityChanged`. Header line: total and bytes in use. The focus check box (objectName `gpuFocusSelectionCheckBox`).
  - Visibility persists through the existing `saveState()` / `restoreState()` of the main window (the dock has an objectName).

- [ ] **Step 1: Write the failing tests in `TestGPUMemoryPanel.cpp`** (no GL: reservations with `resize` on a local residency are enough; use `ccGLProcessMemoryResidency()` with the test's own holders and clear them in `cleanup`)
  - `listsOneRowPerObject`: two holders of one ownerId and one of another → 2 rows; VRAM is the sum.
  - `stateShowsFromRamForRefused`: a holder with `refusedBytes > 0` and 0 bytes → "From RAM".
  - `rowsSortedByRank`: ranks 7, 2, 5 → rows in order 2, 5, 7 with places 1, 2, 3.
  - `reorderWritesRanks`: move the last row to the top through the panel's reorder entry (the same function the drop calls) → ranks 1..n in the new order and `priorityChanged` emitted once.
  - `focusCheckBoxPersists`: toggle → `ccGui::Parameters().gpuFocusSelection` changes and is saved.
  - `unknownOwnerIsSkipped`: a lookup that returns nullptr → no row, no crash.

- [ ] **Step 2: Run; expect FAIL.**

- [ ] **Step 3: Implement** the panel, then the dock and the Display menu entry in MainWindow.

- [ ] **Step 4: Run** `ctest --preset win-release -R "TestGPUMemoryPanel|TestDisplaySettingsDlg"` — all PASS; build the app (`cmake --build build/app`), no error.

- [ ] **Step 5: Commit** `feat: GPU memory panel with priority per object (#112)`.

---

## Owner check (after Task 7)
- Two large clouds and a large mesh; a small total.
- Drag one cloud to place 1: it keeps full detail while rotating; the objects below it draw from RAM when memory is short.
- Turn focus on; select the other cloud: the detail moves to it.
- The panel shows the place, the VRAM and the state of each object.
