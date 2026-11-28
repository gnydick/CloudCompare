# Cloud render performance Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A large point cloud draws from whole-cloud GPU buffers: few draw calls, no per-frame point upload in LOD passes, culled blocks, an auto-pick that never waits, and a GPU memory budget (#67, #65, #69, #73, #71).

**Architecture:** One cache object per `ccPointCloud` holds one `ccGLBufferSlot` per attribute kind, in cloud order. The full draw, the decimated draw and the LOD passes all draw from it; generic parts (failure state, statistics record, block boxes, budget, async depth read) go to `libs/qCC_db` shared files. Every change has a start-up switch, so one build gives "before" and "after".

**Tech Stack:** C++17, Qt 6.11 (`QOpenGLFunctions_2_1`, QTest, QSettings), OpenMP through `ccParallel::ForBlocks`, CMake presets, Ninja, MSVC.

**Spec:** `docs/superpowers/specs/2026-11-27-cloud-render-performance-design.md` (the authority). Prior pattern: `docs/superpowers/specs/2026-11-25-mesh-vbo-cache-design.md`, `docs/superpowers/plans/2026-11-25-mesh-vbo-cache.md`.

## Global Constraints
- Branch `cloud-render-perf`, worktree `M:\CLionProjects\CloudCompare\.claude\worktrees\mesh-vbo-cache`. Work only there.
- Commit with explicit paths only: `git commit -m "<msg>" -- <paths>`. Never `git add -A`. Never `--no-verify`.
- Each commit message names its ticket and ends with the two trailer lines of the session.
- No new external dependency. OpenMP through `ccParallel::ForBlocks` is the only thread tool.
- Generic code goes to a shared file in `libs/qCC_db` (named per task). Never inside `ccPointCloud` or the window class.
- A correctness fix never rides in a performance commit. A bug found on the way: file a `follow-up` issue and go on.
- GL: `QOpenGLFunctions_2_1`, compatibility profile, GLSL `#version 120`, no VAO. All GL calls on the GUI thread.
- After each cloud draw and each failure: `GL_ARRAY_BUFFER` and `GL_ELEMENT_ARRAY_BUFFER` bindings are 0; every attribute array is disabled.
- The cache frees GL buffers only through `ccGLBufferSlot`. No destructor needs a current context.
- The cache and the old `vboSet` never hold buffers for the same cloud at the same time.
- Picture-equality rule (spec "Picture-equality rule"): change on and off give equal images in every pixel and channel. A tolerance needs a measured reason written in the task.
- `MAX_POINT_COUNT_PER_LOD_RENDER_PASS` = 1,048,576 (Release); block size = `ccChunk::SIZE` = 65,536.
- Owner rulings (binding, verbatim, do not reopen):
  - "B but it should be a configurable threshold": LOD level 0 of a cached cloud while moving = stride-decimated draw; setting "Points drawn while moving".
  - "Make it configurable": the GPU memory budget is a user display setting; "automatic" = half the dedicated video memory, else 2 GiB.
  - The all-or-none residency rule is accepted.
- New settings live in the Display options dialog (`libs/CCAppCommon/ui/displaySettingsDlg.ui`, `ccDisplaySettingsDlg`), persisted by `ccGui::ParamStruct::toPersistentSettings` / `fromPersistentSettings` (group `OpenGL`).
- Start-up switches: environment variables, read once in `qCC/main.cpp` before the main window exists. Value `0` turns a change off. The comment block above them is the list of switches.
- Commands (from the worktree; `env.bat` loads MSVC x64 and changes to the worktree):
  - Build: `cmd //c "M:\claude-tmp\env.bat cmake --build --preset win-release"` (add `--target <name>` for one target).
  - Test: `CC_TEST_REQUIRE_GL=1 cmd //c "M:\claude-tmp\env.bat ctest --preset win-release -R <regex> --output-on-failure"`.
  - App build (for measurement only): `cmd //c "M:\claude-tmp\env.bat cmake --build --preset win-release-app"`.
- GL tests use `libs/qCC_db/test/GLTestHarness.h` and `CC_GL_SKIP()`; cloud tests that need a display use `StubDisplay.h`.
- View rule (owner, 2026-11-27, verbatim: "any tests need to make sure that the objects in the scene are centered on the view pivot point and zoomed out enough to hold the objects"); spec "Tests", view rule:
  - Every GL test and every measurement sets the pivot to the bounding-box centre of the displayed objects and zooms out until every object is in view.
  - A partial-view test starts from that view and zooms in toward the pivot only.
  - The test asserts both conditions before it measures or compares. Put the setup and the check in one shared helper beside `GLTestHarness`, written in the first task that needs it; later tasks reuse it.
- The work is done only after one run reports every GL test with zero skipped (`CC_TEST_REQUIRE_GL=1`).
- Models: sonnet for mechanical tasks with complete specs; opus for tasks that need design judgement. Never Fable for mechanical work.
- Code references below use line numbers of `a2a500c7` (equal to HEAD `c92f66a8` for code). Read the code fresh; lines move as tasks land.

## Review Focus
1. Mouse release after a moving frame: the next frame is a full LOD level-0 pass (index map), not the stride picture. Test in Task 10.
2. 3D mouse stop (`set3DMouseActive(false)`, window file `:4573`): the stride picture does not stay on screen. Test in Task 10.
3. A cloud whose displayed SF changes to another SF of the same cloud: the SF buffer is built again, no other buffer is. Test in Task 5.
4. A budget that drops below the bytes in use while clouds are resident: the next frame releases the clouds that no longer fit, and draws them on the bounded path. Test in Task 17.
5. A very small "Points drawn while moving" value: the stride is limited by `GL_MAX_VERTEX_ATTRIB_STRIDE` (cloud file `:3639`-`:3649`); the frame then draws more points than the setting, but never fails. Test in Task 10.

## Step 0 — done (owner, 2026-11-27)
- Frame-rate test, same view, today's build: auto-pick on 24 fps; off 32.5 fps (+35 %) (spec `:256`).
- The spec rule (spec `:255`) applies: #73 is the first step. No implementer task.

## Step 1 — auto-pick read with no wait (#73)

### Task 1: Statistics record and switch list
**Model:** sonnet

**Files:**
- Create: `libs/qCC_db/include/ccGLDrawStats.h`, `libs/qCC_db/src/ccGLDrawStats.cpp`
- Modify: `libs/qCC_db/include/ccGLDrawContext.h` (new member, constructor)
- Modify: `libs/qCC_glWindow/src/ccGLWindowInterface.cpp` (`doPaintGL` `:4838`), `libs/qCC_glWindow/include/ccGLWindowInterface.h`
- Modify: `qCC/main.cpp` (switch block)
- Modify: CMake source lists of `libs/qCC_db` (`include/CMakeLists.txt`, `src/CMakeLists.txt`)
- Test: `libs/qCC_db/test/TestCloudDrawStats.cpp`, `libs/qCC_db/test/CMakeLists.txt`

**Interfaces:**
- Produces `struct QCC_DB_LIB_API ccGLDrawStats`, all fields zero by default:
  - `std::uint64_t cloudDrawCalls, pointsSent, blocksDrawn, blocksTotal;`
  - `std::uint64_t bytesBufferBuilds, bytesStreamUploads, bytesIndexLists;`
  - `std::uint32_t buildsPosition, buildsColor, buildsSF, buildsNormal;`
  - `std::uint32_t pickRequestsStarted, pickReadsNotReady, pickReadsSynchronous;`
  - `std::int64_t lodResetNs, lodVisibilityNs, lodIndexMapNs, lodCopyNs, lodUploadNs, lodDrawNs;`
  - `QString toLogLine() const;` prints every field as `name=value`, zeros included, with prefix `[DrawStats]`.
  - `static void SetEnabled(bool); static bool IsEnabled();` (default false).
- Produces `ccGLDrawStats* CC_DRAW_CONTEXT::drawStats` (default `nullptr`; null means off).
- Produces `const ccGLDrawStats& ccGLWindowInterface::lastDrawStats() const`.
  - `doPaintGL` resets the record, sets `CONTEXT.drawStats` to it when `IsEnabled()`, and prints `toLogLine()` after `swapGLBuffers()`.
- Env var `CC_DIAG_CLOUD_DRAW_STATS=1` calls `ccGLDrawStats::SetEnabled(true)`.
- The comment block in `qCC/main.cpp` lists every switch. Later tasks add their line there.

- [ ] **Step 1: Write the failing tests** in `TestCloudDrawStats` (no GL):
  - `defaultRecordIsZero`: every field of `ccGLDrawStats{}` is 0.
  - `toLogLinePrintsZeros`: a default record gives a line that contains `pickReadsNotReady=0` and `lodDrawNs=0`.
  - `switchDefaultsOff`: `IsEnabled() == false`; after `SetEnabled(true)`, true.
- [ ] **Step 2: Run** `ctest … -R TestCloudDrawStats`. Expected: build fails (no `ccGLDrawStats`).
- [ ] **Step 3: Implement** the record, the context member, the window print and the env var.
- [ ] **Step 4: Run** the full suite. Expected: all pass.
- [ ] **Step 5: Commit** `feat: per-paint draw statistics record (#73)` with the changed paths.

### Task 2: Asynchronous depth read (generic)
**Model:** opus

**Files:**
- Create: `libs/qCC_db/include/ccGLAsyncDepthRead.h`, `libs/qCC_db/src/ccGLAsyncDepthRead.cpp`
- Test: `libs/qCC_db/test/TestGLAsyncDepthRead.cpp`

**Interfaces:**
- Consumes: `ccGLDrawStats` pick fields (Task 1).
- Produces:
```cpp
class QCC_DB_LIB_API ccGLAsyncDepthRead
{
public:
	enum class State { Idle, Pending };
	// Starts glReadPixels(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT) into its PBO, then one GL query
	// (glBeginQuery/glEndQuery GL_SAMPLES_PASSED) directly after it. Reads the bound read framebuffer.
	// False when PBO or query is not available; then nothing is pending.
	bool start(QOpenGLFunctions_2_1* gl, int x, int y, ccGLDrawStats* stats);
	// Never waits: tests GL_QUERY_RESULT_AVAILABLE. When ready, reads the PBO, returns true, state Idle.
	bool poll(QOpenGLFunctions_2_1* gl, GLfloat& depth, ccGLDrawStats* stats);
	void cancel();                      // state Idle; no GL call
	void releaseGL(QOpenGLFunctions_2_1* gl);  // deletes PBO and query; context current
	State state() const;
};
```
- `poll` increments `pickReadsNotReady` if it ever reads the PBO before the query is available (must stay 0).
- The caller binds the depth source; the class binds no FBO.

- [ ] **Step 1: Write the failing GL tests** (harness FBO with a quad at a known depth):
  - `resultEqualsSyncRead`: start, poll until true; depth equals a synchronous `glReadPixels` of the same pixel.
  - `pollNeverWaits`: 20 start/poll cycles with heavy draws between; `pickReadsNotReady == 0`; each `poll` call returns in under 1 ms (report the max).
  - `cancelDropsPending`: start, cancel; `state() == Idle`; next `poll` returns false; no GL error.
  - `emptyPixelGivesOne`: no geometry; depth 1.0.
- [ ] **Step 2: Run** `ctest … -R TestGLAsyncDepthRead`. Expected: build fails.
- [ ] **Step 3: Implement** the class.
- [ ] **Step 4: Run** the full suite. Expected: all pass.
- [ ] **Step 5: Commit** `feat: depth read that never waits for the GPU (#73)` with the changed paths.

### Task 3: Auto-pick through the asynchronous read
**Model:** opus

**Files:**
- Modify: `libs/qCC_glWindow/include/ccGLWindowInterface.h`, `libs/qCC_glWindow/src/ccGLWindowInterface.cpp` (`draw3D` `:5172`-`:5183`, `doPaintGL` `:4933`-`:4951`, `getGLDepth` PBO branch `:4205`-`:4212` and `:4220`-`:4277`, resize, FBO change, GL release `:465`)
- Modify: `libs/qCC_glWindow/CMakeLists.txt` (`if (BUILD_TESTING) add_subdirectory(test)`)
- Modify: `qCC/main.cpp` (env var `CC_ASYNC_AUTOPICK`)
- Create: `libs/qCC_glWindow/test/CMakeLists.txt`, `libs/qCC_glWindow/test/TestWindowAutoPick.cpp`

**Interfaces:**
- Consumes: `ccGLAsyncDepthRead` (Task 2).
- Produces `static void ccGLWindowInterface::SetAsyncAutoPickEnabled(bool); static bool IsAsyncAutoPickEnabled();` (default true).
- Produces a private `void startAutoPickRequest(CC_DRAW_CONTEXT&)`. It binds the main FBO in its own small scope (one place for `DepthSourceBinding` after the navlib merge) and keeps the camera of this 3D pass (matrices of `:5081`-`:5110`).
- Rules (spec "Auto-pick read"):
  - start when auto-pick on, not stereo, no request pending, `!m_mouseMoved`;
  - each paint polls first; a single-shot `QTimer` (16 ms) polls while a request is pending and no paint comes;
  - on ready: unproject with the camera of the request; depth 1.0 gives no change; else `setPivotPoint(P, true, false)` when `:4934`-`:4937` hold;
  - resize, FBO change and GL release cancel the request;
  - stereo or no PBO or no query: today's synchronous path;
  - the 100 ms rule (`:4228`) and the map (`:4251`-`:4258`) go away; `getGLDepth` keeps its synchronous path for `:6496` and `:6564`.
- Test fixture: a `ccGLWindow` subclass made like `TestWindow` in branch `navlib-3d-mouse`, file `libs/qCC_glWindow/test/TestWindowHit.cpp` (same shape; that branch joins the two `CMakeLists.txt` files at merge). Link `GLTestHarness`, `QCC_GL_LIB`, `Qt6::Test`.

- [ ] **Step 1: Write the failing window tests** in `TestWindowAutoPick` (a plane in view; `ccGLDrawStats::SetEnabled(true)`):
  - `twentyPaintsNeverWait`: 20 paints; sum of `pickReadsNotReady == 0` and `pickReadsSynchronous == 0`.
  - `stillViewPivotEqualsSyncPivot`: after the request ends, pivot equals the pivot of `SetAsyncAutoPickEnabled(false)` for the same frame.
  - `mouseMovedStartsNoRequest`: `pickRequestsStarted == 0`.
  - `resizeCancels`: resize with a pending request; pivot unchanged; no GL error.
  - `stereoKeepsSyncPick`: stereo on; pivot equals today's.
  - `emptyCenterKeepsPivot`: no geometry at the center.
- [ ] **Step 2: Run** `ctest … -R TestWindowAutoPick`. Expected: FAIL.
- [ ] **Step 3: Implement** the request, the poll, the timer, the cancels and the env var.
- [ ] **Step 4: Run** the full suite. Expected: all pass.
- [ ] **Step 5: Commit** `perf: auto-pick rotation center with no GPU wait (#73)` with the changed paths.

### Controller step after Task 3 (not an implementer task)
- Owner: part A (A1 and A2) and part C, `CC_ASYNC_AUTOPICK` on and off.

## Step 2 — cloud GPU cache and full draw (#67)

### Task 4: Generic failure state and old-path counters
**Model:** sonnet

**Files:**
- Create: `libs/qCC_db/include/ccGLCacheFailureState.h` (body moved from `ccMeshGLCache.h:93`-`:150`)
- Modify: `libs/qCC_db/include/ccMeshGLCache.h`, `libs/qCC_db/src/ccMeshGLCache.cpp:53`, `libs/qCC_db/include/ccGenericMesh.h:43`, `:553`, `libs/qCC_db/src/ccGenericMesh.cpp:730`-`:733`
- Modify: `libs/qCC_db/src/ccPointCloud.cpp` (old-path counters: `glDrawArrays` at `:4153` and `:4216`; the stream `write` calls in `glChunk*Pointer` and `glLODChunk*Pointer`)
- Test: `libs/qCC_db/test/TestCloudDrawStats.cpp`

**Interfaces:**
- Consumes: `ccGLDrawStats` (Task 1).
- Produces `class ccGLCacheFailureState` (same members as today's `ccMeshCacheFailureState`). Rename every use; no alias (a forward declaration cannot name an alias).
- Old path, when `context.drawStats` is not null: `cloudDrawCalls` +1 per `glDrawArrays`; `pointsSent` + its count; `bytesStreamUploads` + each stream `write` size.

- [ ] **Step 1: Write the failing GL tests** in `TestCloudDrawStats` (`StubDisplay`, cloud with RGB):
  - `oldPathFullDrawCounts_data/…`: rows 1; 65,536; 65,537; 300,000 points. Assert `cloudDrawCalls` = `ceil(n / 65536)` (300,000 gives 5) and `pointsSent == n`.
  - `nullStatsPointerIsSafe`: a draw with `drawStats == nullptr` gives the same image as with a record.
- [ ] **Step 2: Run** `ctest … -R TestCloudDrawStats`. Expected: the new tests fail.
- [ ] **Step 3: Implement** the failure-state move and the old-path counters.
- [ ] **Step 4: Run** the full suite. Expected: all pass, the mesh tests included.
- [ ] **Step 5: Commit** `refactor: generic GPU cache failure state; old-path cloud draw counters (#67)` with the changed paths.

### Task 5: Cloud GPU cache object
**Model:** opus

**Files:**
- Create: `libs/qCC_db/include/ccPointCloudGLCache.h`, `libs/qCC_db/src/ccPointCloudGLCache.cpp`
- Modify: `libs/qCC_db/include/ccGLBufferSlot.h`, `libs/qCC_db/src/ccGLBufferSlot.cpp` (sliced `upload`)
- Modify: `libs/qCC_db/include/ccPointCloud.h`, `libs/qCC_db/src/ccPointCloud.cpp` (member, `releaseGLCache`, switch)
- Modify: CMake source lists of `libs/qCC_db` (`include/CMakeLists.txt`, `src/CMakeLists.txt`)
- Test: `libs/qCC_db/test/TestCloudGLCache.cpp`

**Interfaces:**
- Consumes: `ccGLDrawStats` (Task 1), `ccGLCacheFailureState` (Task 4), `ccGLBufferSlot`, `ccChangeStamp`, `ccMeshBufferFill::FillVertexNormalIndexes(nullptr, cloud, dst, mode)`.
- Produces:
```cpp
enum class ccCloudBufferKind { Position, Color, SF, NormalIndex, Count };
constexpr unsigned ccCloudBufferBit(ccCloudBufferKind k) { return 1u << static_cast<unsigned>(k); }
enum class ccCloudCachePrepare { Ready, SourceCheckFailed, RebuildFailed, Marked };
class QCC_DB_LIB_API ccPointCloudGLCache
{
public:
	explicit ccPointCloudGLCache(ccPointCloud& cloud);
	ccCloudCachePrepare prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, ccGLDrawStats* stats);
	bool bind(ccCloudBufferKind kind);              // caller resets the binding
	void release();                                 // no GL call
	std::size_t entryCount(ccCloudBufferKind kind) const;
	std::size_t byteCount() const;                  // sum over the built slots
	unsigned rebuildCount(ccCloudBufferKind kind) const;
};
```
- Produces on `ccPointCloud`: `ccPointCloudGLCache& glCache();`, `void releaseGLCache();`, `static void SetGLCacheEnabled(bool); static bool IsGLCacheEnabled();` (form of `ccGenericMesh.h:389`, default true).
- Kinds (spec "Cloud GPU cache"):
  - Position: 3 × `PointCoordinateType`, stamp `{pointsStamp}`, direct upload of the point array.
  - Color: 4 × `GL_UNSIGNED_BYTE`, stamp `{colorsStamp}`, direct upload of `m_rgbaColors`.
  - SF: 1 × `GL_FLOAT`, stamp `{displayed SF changeStamp()}`, direct upload of the SF data as `:3173` sends it.
  - NormalIndex: 1 × `GL_FLOAT`, stamp `{normalsStamp}`, parallel fill with `FillVertexNormalIndexes`.
  - Entry count of each kind = `cloud.size()`. A `static_assert` on the element size guards each direct upload.
- Read `current()` of each stamp before any read of its source.
- Size check before a build: color table, normals table and SF each hold `cloud.size()` entries. Fail: `SourceCheckFailed`, one warning per stamp value (`warningIsDue`).
- Allocation failure: set the failed mark with values `{points, colors, normals, SF, size}`, release every slot, one warning, return `RebuildFailed`. Later calls return `Marked` until a value differs.
- `ccGLBufferSlot::upload` writes in slices of 64 MiB (`glBufferData` with null, then `glBufferSubData` per slice). Its contract and the mesh tests stay.
- `stats`: add built bytes to `bytesBufferBuilds` and one to `builds<Kind>` per build.

- [ ] **Step 1: Write the failing GL tests** in `TestCloudGLCache`:
  - `secondPrepareBuildsNothing`: two `prepare` calls; `rebuildCount` of each kind stays 1; `bytesBufferBuilds == 0` in the second record.
  - `eachChangeBuildsOnlyItsBuffer_data/…`: rows points touched, colors touched, normals touched, SF data touched, another SF displayed, point count changed (all kinds). Assert only the named kinds rebuild.
  - `shortSourceFailsCheck_data/…`: rows short color table, short normals table, short SF. Assert `SourceCheckFailed`, 0 builds, one warning over two calls.
  - `injectedAllocationFailureMarks`: `ccGLBufferTestHooks::failNextAllocation = true`. Assert `RebuildFailed`, then `Marked`, `byteCount() == 0`, one warning; after `pointsHaveChanged()`, `Ready`.
  - `bindingsZeroAfterPrepare`: array buffer binding 0 after success and after each failure.
  - `releaseNeedsNoContext`: build, `doneCurrent()`, destroy the cloud. No crash. Repeat after the harness is destroyed.
  - `secondShareGroupRebuilds`: `GLTestHarnessPair` with `Sharing::None`; prepare in the second context rebuilds each kind.
- [ ] **Step 2: Run** `ctest … -R TestCloudGLCache`. Expected: build fails (no `ccPointCloudGLCache`).
- [ ] **Step 3: Implement** the cache, the sliced upload, the member and the switch.
- [ ] **Step 4: Run** the full suite. Expected: all pass (`TestMeshGLCache`, `TestMeshBufferLife` included).
- [ ] **Step 5: Commit** `feat: whole-cloud GPU buffer cache (#67)` with the changed paths.

### Task 6: Full draw, decimated draw and picking from the cache
**Model:** opus

**Files:**
- Modify: `libs/qCC_db/src/ccPointCloud.cpp` (`drawMeOnly` `:3477`-`:4268`; `setDisplay` `:709`; `removeFromDisplay` `:6337`; destructor `:664`)
- Modify: `libs/qCC_db/src/ccMeshGLCacheRelease.cpp`, `libs/qCC_db/include/ccMeshGLCacheRelease.h` (walk also releases clouds)
- Modify: `qCC/main.cpp` (env var `CC_CLOUD_GL_CACHE`)
- Test: `libs/qCC_db/test/TestCloudCachedDraw.cpp`, `libs/qCC_db/test/TestMeshGLCacheRelease.cpp`

**Interfaces:**
- Consumes: `ccPointCloudGLCache` (Task 5), `ccGLDrawStats` (Task 1).
- Produces `ccPointCloud::DrawPath { Cached, Old }` and `DrawPath ccPointCloud::lastDrawPath() const` (for tests).
- Path choice (spec "Path choice"): cached only when all hold:
  - `IsGLCacheEnabled()`; `context.useVBOs`; `prog` is not null after the program build (`:3819`);
  - no visibility table (`:3717`); `size() <= ccGLBufferSlot::MaxEntryCount`;
  - no failed mark; the size check passes (a `prepare` result of `Ready`).
- The choice runs after the program build and before the first buffer bind (`:4062`). No exit from the cached path after it. The `glPushAttrib` at `:3657` stays on both paths.
- A cloud that enters the cached path calls `releaseVBOs()` first. A cloud that leaves it calls `releaseGLCache()`.
- A cloud with a color override is a candidate; it asks for Position only.
- In this task, an LOD pass (`toDisplay.indexMap != nullptr`) stays on the old path.
- Full draw: bind each needed kind once, one pointer call per attribute with stride 0, one `glDrawArrays(GL_POINTS, 0, size())`.
- Decimated draw (`decimStep > 1`): one `glDrawArrays` per block of 65,536, pointer offset = block start × element size, stride = `decimStep` × element size, count = `floor(blockSize / decimStep)` (as `:4210`-`:4213`).
- Program, uniforms, textures and GL state as `:4073`-`:4105`. Picking flags as `:3524`-`:3543`.
- `ccReleaseMeshGLCaches` keeps its name and return value (mesh count); its walk also calls `releaseGLCache()` on each `CC_TYPES::POINT_CLOUD` that is a `ccPointCloud`.
- `setDisplay` (display change), `removeFromDisplay` (same display) and the destructor release the cache.
- Env var `CC_CLOUD_GL_CACHE=0` calls `ccPointCloud::SetGLCacheEnabled(false)`.

- [ ] **Step 1: Write the failing GL tests** in `TestCloudCachedDraw`. Each image test compares the cached image with the image of the same cloud and `SetGLCacheEnabled(false)`; `DifferingPixels == 0`:
  - `cachedEqualsOld_data/…`: modes no color, RGB, SF, SF with hidden values, normals with light, color override, entity picking, point size 5, a clip plane, a GL transformation; sizes 1; 65,536; 65,537; 300,000. Assert `lastDrawPath() == Cached` (picking row included).
  - `fullDrawIssuesOneCall`: 300,000 points; `cloudDrawCalls == 1` (old path: 5).
  - `secondDrawUploadsNothing_data/…`: each mode; second record has `bytesBufferBuilds == 0` and `bytesStreamUploads == 0`.
  - `sfCloudBuildsNoColorBuffer`: RGB and SF on the cloud, SF shown; `entryCount(Color) == 0`.
  - `decimatedEqualsOld_data/…`: `decimStep` 2, 3 and 170 (set through `minLODPointCount` and an LOD structure under construction, or a test hook that sets `decimStep`).
  - `releaseThenRebuild_data/…`: rows `setDisplay(other)`, `removeFromDisplay`, `ccReleaseMeshGLCaches(root)`; next draw rebuilds each kind once.
  - `failureDrawsOldPath`: injected allocation failure; image equals old path; `lastDrawPath() == Old`; one warning; bindings 0.
  - `visibilityTableUsesOldPath`: `lastDrawPath() == Old`.
- [ ] **Step 2: Add** `releaseWalkCountsMeshesAndReleasesClouds` to `TestMeshGLCacheRelease`: a tree with 2 meshes and 1 cloud; return 2; the cloud rebuilds on the next draw.
- [ ] **Step 3: Run** `ctest … -R "TestCloudCachedDraw|TestMeshGLCacheRelease"`. Expected: the new tests fail.
- [ ] **Step 4: Implement** the path choice, the two draws, the release points and the env var.
- [ ] **Step 5: Run** the full suite. Expected: all pass. Report the renderer line of the harness.
- [ ] **Step 6: Commit** `perf: draw point clouds from the whole-cloud GPU cache (#67)` with the changed paths.

### Task 7: Position buffer above 4 GiB
**Model:** sonnet

**Files:**
- Test: `libs/qCC_db/test/TestCloudLargeBuffer.cpp`, `libs/qCC_db/test/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 6 cached draw.
- The test runs only when `CC_TEST_LARGE_GL=1`; else `QSKIP("needs CC_TEST_LARGE_GL=1")`.
- Hole: no continuous check runs it. It must pass once on the RTX 4090 before step 1 is done.

- [ ] **Step 1: Write** `largePositionBufferDrawsLastBlock`: a cloud of 358,000,000 points (above 4 GiB of positions); all points at z = 0 outside the view, except the last block, which forms a known square. Assert `byteCount()` > 4,294,967,296 and the image equals the image of a small cloud that holds only that square.
- [ ] **Step 2: Run** `CC_TEST_LARGE_GL=1 CC_TEST_REQUIRE_GL=1 cmd //c "M:\claude-tmp\env.bat ctest --preset win-release -R TestCloudLargeBuffer --output-on-failure"`. Expected: PASS. Report the time and the GPU memory line.
- [ ] **Step 3: Commit** `test: whole-cloud position buffer above 4 GiB (#67)` with the 2 paths.

### Controller step after Task 7 (not an implementer task)
- Owner: spec "Measurement" part A, `CC_CLOUD_GL_CACHE` on and off.

## Step 3 — LOD passes from the cache (#65)

### Task 8a: LOD frame-rate test
**Model:** opus

**Why:** owner, 2026-11-27, verbatim: "we're not sure if lod is slow. it should really be tested with the object taking lod into effect, but if you run the fps test it will cancel if you interact with the program". Spec "Measurement", part B.

**Files:**
- Modify: `libs/qCC_glWindow/src/ccGLWindowInterface.cpp` (frame-rate test `:4742`-`:4830`), its header
- Modify: `qCC/mainwindow.cpp` and `qCC/ui_templates/mainWindow.ui` (Display menu action "Test Frame Rate (LOD)", next to "Test Frame Rate")
- Test: `libs/qCC_glWindow/test` (window fixture from Task 3)

**Interfaces:**
- Produces `void ccGLWindowInterface::startLODFrameRateTest(); bool isLODFrameRateTestInProgress();`
- Reuses the timer and the view turn of the frame-rate test; does not call `stopLODCycle()`.
- Phase 1: 10 s; every frame is a moving frame (the same flag mouse turning sets), so LOD level 0 runs each frame.
- Phase 2: the view stops; ends when the LOD cycle reports the full picture, or after 60 s (then it says "incomplete").
- Records the duration of every frame; prints: `LOD test: moving median <ms> p90 <ms> frames <n>; still: full picture in <ms>, <k> passes`.
- Refuses to start (one console line, no change of view) when any displayed cloud above `minLODPointCount` has no ready LOD structure, or when "decimate cloud on move" is off.
- Applies the view rule helper (Global Constraints) before it starts; restores the view matrix at the end as the frame-rate test does.
- User input during the test stops it, as the frame-rate test does; the console line then says "cancelled".

- [ ] **Step 1: Write** GL tests: `lodTestRunsLevel0WhileMoving` (phase-1 frames all have LOD level 0 in the draw statistics); `lodTestReachesFullPicture` (phase 2 ends with the LOD cycle complete); `lodTestRefusesWithoutLODStructure`; `lodTestRestoresView`.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement** the test mode and the menu action.
- [ ] **Step 4: Run** the full suite. Expected: all pass.
- [ ] **Step 5: Commit** `feat: LOD frame-rate test that keeps LOD on (#65)` with the changed paths.

### Controller step after Task 8a (not an implementer task)
- Owner: run "Test Frame Rate (LOD)" on today's code path (no cache), 3 runs, view rule. This is the LOD baseline.
- If the moving median is already at or below 20 ms, report to the owner before Tasks 9 and 10: LOD may not be slow.

### Task 8: LOD pass timers
**Model:** sonnet

**Files:**
- Modify: `libs/qCC_db/src/ccPointCloud.cpp` (`:3600`-`:3625`, `:4120`-`:4185`)
- Modify: `libs/qCC_db/src/ccPointCloudLOD.cpp` (`flagVisibility` reset `:513`-`:530`)
- Test: `libs/qCC_db/test/TestCloudDrawStats.cpp`

**Interfaces:**
- Consumes: `ccGLDrawStats` LOD fields (Task 1).
- Timers use `QElapsedTimer::nsecsElapsed()`, only when `context.drawStats` is not null.
- `lodResetNs` + `lodVisibilityNs` time `flagVisibility`; split them inside `ccPointCloudLOD` through an optional `ccGLDrawStats*` argument.
- `lodCopyNs` times the `glLODChunk*Pointer` copies; `lodUploadNs` the stream `write` calls; `lodDrawNs` the `glDrawArrays`.

- [ ] **Step 1: Write** `lodPassTimersAreSet`: a cloud above `minLODPointCount` with a ready LOD structure, `StubDisplay` camera; level 0 record has `lodIndexMapNs > 0`, `lodCopyNs > 0`, `lodUploadNs > 0`; a full draw record has all LOD fields 0.
- [ ] **Step 2: Run** `ctest … -R TestCloudDrawStats`. Expected: FAIL.
- [ ] **Step 3: Implement** the timers.
- [ ] **Step 4: Run** the full suite. Expected: all pass.
- [ ] **Step 5: Commit** `feat: LOD pass timers in the draw statistics (#65)` with the changed paths.

### Controller step after Task 8 (not an implementer task)
- Owner: "Test Frame Rate (LOD)" (Task 8a) with `CC_DIAG_CLOUD_DRAW_STATS=1`. Record the LOD fields.
- Stop rule (spec `:325`): if copy + upload are less than half of the pass, stop and report before Task 9.

### Task 9: LOD passes drawn from the cache
**Model:** opus

**Files:**
- Modify: `libs/qCC_db/src/ccPointCloud.cpp` (`:3568`-`:3574`, `:4062`-`:4185`)
- Modify: `qCC/main.cpp` (env var `CC_CLOUD_LOD_FROM_CACHE`)
- Test: `libs/qCC_db/test/TestCloudLODCachedDraw.cpp`

**Interfaces:**
- Consumes: Task 6 path choice and cache; Task 8 timers.
- Produces `static void ccPointCloud::SetLODFromCacheEnabled(bool); static bool IsLODFromCacheEnabled();` (default true).
- An LOD pass of a cached cloud (switch on, cache entry count = `size()`):
  - builds the stale buffers first, as a full draw;
  - binds the cache buffers with stride 0;
  - draws `glDrawElements(GL_POINTS, count, GL_UNSIGNED_INT, indexMap.data() + startIndex)` with a client index pointer (element buffer binding 0);
  - adds `4 × count` to `bytesIndexLists`.
- `releaseVBOs()` at `:3573` runs for the old path only.
- Index map, visibility reset and test stay as they are.

- [ ] **Step 1: Write the failing GL tests** in `TestCloudLODCachedDraw` (each image against `SetLODFromCacheEnabled(false)`, `DifferingPixels == 0`; RGB, SF and normals rows):
  - `lodPassEqualsOld_data/…`: level 0, then 3 refinement passes.
  - `lodPassUploadsOnlyIndexes`: `bytesStreamUploads == 0`, `bytesBufferBuilds == 0` after the first pass, `bytesIndexLists == 4 × pointsSent`.
  - `fullDrawAfterLODBuildsNothing`: LOD frames, then a full draw; `buildsPosition == 0` and `bytesBufferBuilds == 0` in the full draw.
  - `visibilityTableUsesOldLODPass`: `lastDrawPath() == Old`.
- [ ] **Step 2: Run** `ctest … -R TestCloudLODCachedDraw`. Expected: FAIL.
- [ ] **Step 3: Implement** the cached LOD pass and the env var.
- [ ] **Step 4: Run** the full suite. Expected: all pass.
- [ ] **Step 5: Commit** `perf: draw LOD passes from the cloud GPU cache (#65)` with the changed paths.

### Task 10: Stride-decimated level 0 while the camera moves
**Model:** opus

**Files:**
- Modify: `libs/qCC_db/include/ccGLDrawContext.h` (2 members)
- Modify: `libs/qCC_db/src/ccPointCloud.cpp` (LOD block `:3546`-`:3653`)
- Modify: `libs/qCC_glWindow/src/ccGLWindowInterface.cpp` (context setup `:1872`-`:1878`)
- Test: `libs/qCC_db/test/TestCloudLODCachedDraw.cpp`

**Interfaces:**
- Consumes: Task 9 cached LOD pass; Task 6 decimated draw.
- Produces in `ccGLDrawContext`: `bool cameraMoving = false;` and `unsigned movingCloudPointCount = 50000000;` (provisional; Task 12 sets the measured value).
- Window sets `CONTEXT.cameraMoving = m_mouseMoved;`. `movingCloudPointCount` comes from Task 11; until then the context default.
- Rule: cached cloud, LOD active (`:3549`-`:3552`), LOD structure ready, `currentLODLevel == 0`, `cameraMoving`:
  - no `flagVisibility`, no index map;
  - decimated draw of Task 6 with `decimStep = ceil(size() / movingCloudPointCount)`, clamped as `:3649`;
  - `context.moreLODPointsAvailable = true; context.higherLODLevelsAvailable = false;` so the cycle stays at level 0.
- A camera that stops gives a level-0 frame with `cameraMoving == false`: today's LOD pass from the cache.

- [ ] **Step 1: Write the failing GL tests**:
  - `movingLevel0IsStrideDraw`: 300,000 points, `minLODPointCount` 100,000, `movingCloudPointCount` 100,000, `cameraMoving` true; `pointsSent == 3 × floor(65536/3) × 4 + floor(37856/3)`, `lodVisibilityNs == 0`, `bytesIndexLists == 0`, `moreLODPointsAvailable` true.
  - `stillLevel0IsIndexPass`: same cloud, `cameraMoving` false; `bytesIndexLists > 0`; image equals `lodPassEqualsOld` level 0.
  - `smallThresholdIsClamped`: `movingCloudPointCount` 1; `decimStep` equals the clamp; the draw succeeds; bindings 0.
  - `notCachedCloudKeepsOldLevel0`: cache switch off; `cameraMoving` true; image equals today's level 0.
- [ ] **Step 2: Write the failing window test** `strideFrameEndsOnStop` in `libs/qCC_glWindow/test/TestWindowCloudLOD.cpp` (the `ccGLWindow` fixture of Task 3; register the test in `libs/qCC_glWindow/test/CMakeLists.txt`): after a mouse drag release, and after `set3DMouseActive(false)`, the next painted frame has `bytesIndexLists > 0`. If no redraw follows `set3DMouseActive(false)`, report it; do not fix it in this task.
- [ ] **Step 3: Run** `ctest … -R "TestCloudLODCachedDraw|TestWindowCloudLOD"`. Expected: FAIL.
- [ ] **Step 4: Implement** the members, the window line and the rule.
- [ ] **Step 5: Run** the full suite. Expected: all pass.
- [ ] **Step 6: Commit** `perf: stride-decimated level 0 of cached clouds while the camera moves (#65)` with the changed paths.

### Task 11: Setting "Points drawn while moving"
**Model:** sonnet

**Files:**
- Modify: `libs/qCC_glWindow/include/ccGuiParameters.h`, `libs/qCC_glWindow/src/ccGuiParameters.cpp` (`reset` `:60`-`:110`, `fromPersistentSettings` `:115`-`:157`, `toPersistentSettings` `:159`-`:200`)
- Modify: `libs/qCC_glWindow/src/ccGLWindowInterface.cpp` (`:1873`)
- Modify: `libs/CCAppCommon/ui/displaySettingsDlg.ui` (`formLayout`, after row 4 `decimateMeshBox`), `libs/CCAppCommon/src/ccDisplaySettingsDlg.cpp`, `libs/CCAppCommon/include/ccDisplaySettingsDlg.h`
- Test: `libs/CCAppCommon/test/TestDisplaySettingsDlg.cpp`, `libs/CCAppCommon/CMakeLists.txt` (test registration next to `CheckDecimateTooltip`, `:51`)

**Interfaces:**
- Consumes: `ccGLDrawContext::movingCloudPointCount` (Task 10).
- Produces `unsigned ccGui::ParamStruct::movingCloudPointCount;` default `50000000` (provisional), key `"movingCloudPointCount"`.
- Window: `CONTEXT.movingCloudPointCount = guiParams.movingCloudPointCount;`.
- Dialog: new row: `QLabel` text `Points drawn while moving`; `QDoubleSpinBox` `movingPointCountDoubleSpinBox`, suffix ` M. points`, 1 decimal, minimum 0.1, maximum 10000, tool tip `Most points that one frame of a moving cloud draws (clouds held on the GPU)`.
  - `refresh()` sets value = count / 1,000,000; the slot `changeMovingPointCount(double)` stores `val × 1,000,000`.
- Renumber the later rows of `formLayout`.

- [ ] **Step 1: Write the failing tests** in `TestDisplaySettingsDlg` (QApplication; `QSettings` redirected to a temporary directory with `QSettings::setPath` and a test organization name):
  - `movingPointCountDefault`: `ParamStruct().movingCloudPointCount == 50000000`.
  - `movingPointCountPersists`: set 12,000,000, `toPersistentSettings`, a new struct `fromPersistentSettings`; equal.
  - `dialogShowsAndAppliesMovingPointCount`: `ccGui::Set` with 12,000,000; the dialog widget shows 12.0; set 3.5 and call `apply()`; `ccGui::Parameters().movingCloudPointCount == 3500000`.
- [ ] **Step 2: Run** `ctest … -R TestDisplaySettingsDlg`. Expected: build fails.
- [ ] **Step 3: Implement** the field, the persistence, the dialog row and the window line.
- [ ] **Step 4: Run** the full suite, `CheckDecimateTooltip` included. Expected: all pass.
- [ ] **Step 5: Commit** `feat: display setting for the points drawn while a cloud moves (#65)` with the changed paths.

### Controller step after Task 11: default by measurement (not an implementer task)
- Owner's scene, `win-release-app`, `CC_DIAG_CLOUD_DRAW_STATS=1`, part B.
- Run values 10, 25, 50, 100 and 200 million points; 3 runs each, alternate order.
- Pick the largest round count with median moving frame ≤ 10 ms (spec `:195`). Record the table in #65.
- Also run part B with `CC_CLOUD_LOD_FROM_CACHE` on and off, and part D.

### Task 12: Set the measured default
**Model:** sonnet

**Files:**
- Modify: `libs/qCC_glWindow/src/ccGuiParameters.cpp` (3 places), `libs/qCC_db/include/ccGLDrawContext.h` (constructor), `libs/CCAppCommon/test/TestDisplaySettingsDlg.cpp` (`movingPointCountDefault`), `libs/qCC_db/test/TestCloudLODCachedDraw.cpp` if it reads the default

**Interfaces:**
- Consumes: the value `N` from the controller step (given in the dispatch).

- [ ] **Step 1: Change** the expected value in `movingPointCountDefault` to `N`. Run; expected FAIL.
- [ ] **Step 2: Change** the default in `reset`, `fromPersistentSettings` and the context constructor to `N`.
- [ ] **Step 3: Run** the full suite. Expected: all pass.
- [ ] **Step 4: Commit** `perf: default points drawn while moving, from measurement (#65)` with the changed paths.

## Step 4 — frustum culling of blocks (#69)

### Task 13: Block box table, frustum test, range merge (generic, no GL)
**Model:** sonnet

**Files:**
- Create: `libs/qCC_db/include/ccBlockBoxes.h`, `libs/qCC_db/src/ccBlockBoxes.cpp`
- Test: `libs/qCC_db/test/TestBlockBoxes.cpp`

**Interfaces:**
- Produces in namespace `ccBlockBoxes`:
```cpp
struct Box { float min[3]; float max[3]; };
// One box per block of blockSize points of 'points' (count entries). May throw std::bad_alloc.
QCC_DB_LIB_API void Compute(const CCVector3* points, std::size_t count, std::size_t blockSize, std::vector<Box>& boxes, ccParallel::Mode mode);
// True when the box can hold a visible point. 'mvp' is column-major (OpenGL order).
// marginX = pointSize / viewportWidth, marginY = pointSize / viewportHeight (half point size, in NDC).
QCC_DB_LIB_API bool MayBeVisible(const Box& box, const double mvp[16], double marginX, double marginY);
struct Range { GLint first; GLsizei count; };
// Adjacent visible blocks merge into one range. Block b covers [b*blockSize, min((b+1)*blockSize, total)).
QCC_DB_LIB_API void MergeVisible(const std::vector<char>& visible, std::size_t blockSize, std::size_t total, std::vector<Range>& ranges);
}
```
- `MayBeVisible`: transform the 8 corners to clip space `(x, y, z, w)`. Return false only when all 8 fail the same test:
  - left `x + (1 + marginX) w < 0`; right `(1 + marginX) w - x < 0`; bottom `y + (1 + marginY) w < 0`; top `(1 + marginY) w - y < 0`.
  - No near, far or user clip plane test (spec `:340`).

- [ ] **Step 1: Write the failing tests**:
  - `boxesHoldTheirPoints`: random 300,000 points; every point is inside the box of its block; last block shorter.
  - `parallelEqualsSerial`: equal tables.
  - `neverSkipsVisiblePoint`: 10,000 random boxes and views (ortho and perspective); for each box that holds a random point with NDC x, y in [-1, 1] and w > 0, `MayBeVisible` is true.
  - `skipsBoxBehindLeftPlane`: a box fully left of the view, margin 0; false.
  - `marginKeepsEdgeBox`: a box just outside the right plane, within the margin; true.
  - `mergeGivesSamePointSet_data/…`: patterns all visible, none, alternate, last block only; the union of ranges equals the union of visible blocks; no two ranges touch.
- [ ] **Step 2: Run** `ctest … -R TestBlockBoxes`. Expected: build fails.
- [ ] **Step 3: Implement** the three functions with `ccParallel::ForBlocks`.
- [ ] **Step 4: Run** the full suite. Expected: all pass.
- [ ] **Step 5: Commit** `feat: block bounding boxes and clip-space frustum test (#69)` with the 3 paths and the CMake lists.

### Task 14: Box table in the cache, and the culled-share count
**Model:** sonnet

**Files:**
- Modify: `libs/qCC_db/include/ccPointCloudGLCache.h`, `libs/qCC_db/src/ccPointCloudGLCache.cpp`
- Modify: `libs/qCC_db/src/ccPointCloud.cpp` (cached full and decimated draw)
- Test: `libs/qCC_db/test/TestCloudCulling.cpp`, `libs/qCC_db/test/GLTestHarness.h`, `libs/qCC_db/test/GLTestHarness.cpp`

**Interfaces:**
- Consumes: `ccBlockBoxes` (Task 13).
- Produces `const std::vector<ccBlockBoxes::Box>& ccPointCloudGLCache::blockBoxes() const;` computed in the frame that builds Position, for that points stamp value. On `std::bad_alloc`: empty table, no cull.
- Each cached full and decimated draw sets `blocksTotal` and `blocksDrawn` (= blocks with `MayBeVisible` true). The draw still draws every block in this task.
- MVP: `GL_PROJECTION_MATRIX` × `GL_MODELVIEW_MATRIX`, read as `:3594`-`:3596`. Viewport from `GL_VIEWPORT`. Point size: `m_pointSize`, or `GL_POINT_SIZE` when 0.
- Produces in `GLTestHarness`: `QImage renderWithView(ccHObject& entity, const ccGLMatrixd& projection, const ccGLMatrixd& modelView);`.

- [ ] **Step 1: Write the failing GL tests** in `TestCloudCulling`:
  - `boxesChangeOnlyWithPoints`: a points change rebuilds the table; colors, normals, SF changes do not.
  - `partialViewCountsFewerBlocks`: a view on a quarter of a 300,000-point cloud laid out in block order; `blocksDrawn < blocksTotal`.
- [ ] **Step 2: Run** `ctest … -R TestCloudCulling`. Expected: FAIL.
- [ ] **Step 3: Implement** the table, the counts and the harness function.
- [ ] **Step 4: Run** the full suite. Expected: all pass.
- [ ] **Step 5: Commit** `feat: count the blocks outside the view in cached cloud draws (#69)` with the changed paths.

### Controller step after Task 14 (not an implementer task)
- Owner's cloud, `CC_DIAG_CLOUD_DRAW_STATS=1`: log `blocksDrawn / blocksTotal` at three zoom levels.
- Stop rule (spec `:344`): below 20 % skipped in the closest view → stop, file the spatial-order ticket.

### Task 15: Skip the blocks outside the view
**Model:** opus

**Files:**
- Modify: `libs/qCC_db/src/ccPointCloud.cpp` (cached full and decimated draw)
- Modify: `qCC/main.cpp` (env var `CC_CLOUD_CULLING`)
- Test: `libs/qCC_db/test/TestCloudCulling.cpp`

**Interfaces:**
- Consumes: Task 14 table and counts.
- Produces `static void ccPointCloud::SetBlockCullingEnabled(bool); static bool IsBlockCullingEnabled();` (default true).
- Full draw: visible ranges from `MergeVisible`; one `glDrawArrays` when one range covers all; else one `glMultiDrawArrays`.
- Decimated draw: skip the blocks with `MayBeVisible` false.
- No range: no draw call; bindings 0.
- LOD passes do not cull.

- [ ] **Step 1: Write the failing GL tests** (each against culling off, `DifferingPixels == 0`):
  - `partialViewEqualsUnculled`: `blocksDrawn < blocksTotal`.
  - `emptyViewDrawsNothing`: `blocksDrawn == 0`, `cloudDrawCalls == 0`. `fullViewDrawsAll`: `blocksDrawn == blocksTotal`.
  - `wideEdgePoints_data/…`: point size 10, points at each of the 4 edges.
  - `transformAndPerspective_data/…`: an entity GL transformation; a perspective view.
  - `decimatedCulls`: `decimStep` 3 in a partial view.
- [ ] **Step 2: Run** `ctest … -R TestCloudCulling`. Expected: FAIL.
- [ ] **Step 3: Implement** the cull and the env var.
- [ ] **Step 4: Run** the full suite. Expected: all pass.
- [ ] **Step 5: Commit** `perf: skip cloud blocks outside the view frustum (#69)` with the changed paths.

## Step 5 — GPU memory budget (#71)

### Task 16: Memory budget class and automatic limit
**Model:** sonnet

**Files:**
- Create: `libs/qCC_db/include/ccGLMemoryBudget.h`, `libs/qCC_db/src/ccGLMemoryBudget.cpp`
- Test: `libs/qCC_db/test/TestGLMemoryBudget.cpp`

**Interfaces:**
- Produces:
```cpp
class QCC_DB_LIB_API ccGLMemoryBudget
{
public:
	static constexpr std::uint64_t FallbackLimit = 2ull << 30; // 2 GiB
	void setLimit(std::uint64_t bytes);  // a lower value increments generation()
	std::uint64_t limit() const;
	bool reserve(std::uint64_t bytes);   // false when inUse() + bytes > limit(); nothing reserved
	void release(std::uint64_t bytes);   // asserts bytes <= inUse()
	std::uint64_t inUse() const;
	std::uint64_t generation() const;
};
QCC_DB_LIB_API ccGLMemoryBudget& ccCloudGLMemoryBudget();   // the process budget of cloud caches
// Half of GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX (0x9047, KiB); else half of GL_VBO_FREE_MEMORY_ATI (0x87FB, first value, KiB); else FallbackLimit.
QCC_DB_LIB_API std::uint64_t ccGLAutomaticBudget(QOpenGLFunctions_2_1* gl);
```
- `ccGLAutomaticBudget` checks the extension string before each query and clears GL errors after it.

- [ ] **Step 1: Write the failing tests**:
  - `refusesAboveLimit`, `releaseReturnsBytes`, `lowerLimitBumpsGeneration`, `higherLimitKeepsGeneration` (no GL).
  - `automaticBudgetIsPositive` (GL): result > 0; on the test GPU, half of the reported memory (print it).
- [ ] **Step 2: Run** `ctest … -R TestGLMemoryBudget`. Expected: build fails.
- [ ] **Step 3: Implement** the class and the function.
- [ ] **Step 4: Run** the full suite. Expected: all pass.
- [ ] **Step 5: Commit** `feat: GPU memory budget for cache buffers (#71)` with the changed paths.

### Task 17: Cloud residency through the budget
**Model:** opus

**Files:**
- Modify: `libs/qCC_db/include/ccPointCloudGLCache.h`, `libs/qCC_db/src/ccPointCloudGLCache.cpp`
- Modify: `libs/qCC_db/src/ccPointCloud.cpp` (path choice, LOD block, old `FAILED` handling `:6047`, `:6258`-`:6273`)
- Test: `libs/qCC_db/test/TestCloudBudget.cpp`

**Interfaces:**
- Consumes: `ccCloudGLMemoryBudget()` (Task 16), Tasks 6, 9, 15.
- Produces `ccCloudCachePrepare::BudgetRefused`.
- The cache reserves the bytes of all needed kinds before any build; a refused reserve builds nothing and sets the failed mark ("not resident"). Release returns the bytes.
- A budget `generation()` that differs from the one the cache saw at its reserve: release the reservation and reserve again in the next `prepare`. Accepted: keep the buffers. Refused: release the buffers.
- Not resident, cloud above `minLODPointCount`:
  - LOD ready: every frame is an LOD pass through the stream buffers, also when still, with "decimate cloud on move" off, and in the frame-rate test.
  - LOD not ready: one decimated pass; the CPU copies every `d`-th point and uploads only those; `d = ceil(size() / 4194304)`.
  - Entity picking: one full pass through the stream buffers.
- The old `vboSet::FAILED` state follows the same rule.
- One log line per cloud per mark: cloud name, bytes asked, budget, bytes in use.

- [ ] **Step 1: Write the failing GL tests** in `TestCloudBudget`:
  - `belowSizeMarksAndLogsOnce`: limit below the cloud; mark set; one log line over two frames; `bytesBufferBuilds == 0`.
  - `notResidentLODSendsBoundedPoints`: LOD ready, camera still; `pointsSent <= 1048576` each frame.
  - `notResidentNoLODSendsBoundedPoints`: no LOD; `pointsSent <= 4194304`.
  - `secondCloudFitsAndMatches`: a second cloud fits in the rest; resident; image equals budget-off image.
  - `releaseLetsRefusedCloudBuild`: release the first cloud; the refused cloud builds on its next draw.
  - `lowerLimitReleasesCloud`: two resident clouds; lower the limit to fit one; next frame: one resident, one bounded; `inUse() <= limit()`.
- [ ] **Step 2: Run** `ctest … -R TestCloudBudget`. Expected: FAIL.
- [ ] **Step 3: Implement** the reserve, the generation check and the bounded paths.
- [ ] **Step 4: Run** the full suite. Expected: all pass.
- [ ] **Step 5: Commit** `perf: bounded draw of clouds that do not fit the GPU budget (#71)` with the changed paths.

### Task 18: Setting "GPU memory budget for clouds"
**Model:** sonnet

**Files:**
- Modify: `libs/qCC_glWindow/include/ccGuiParameters.h`, `libs/qCC_glWindow/src/ccGuiParameters.cpp`
- Modify: `libs/qCC_glWindow/src/ccGLWindowInterface.cpp` (context setup `:1860`-`:1880`)
- Modify: `libs/CCAppCommon/ui/displaySettingsDlg.ui`, `libs/CCAppCommon/src/ccDisplaySettingsDlg.cpp`, `libs/CCAppCommon/include/ccDisplaySettingsDlg.h`
- Test: `libs/CCAppCommon/test/TestDisplaySettingsDlg.cpp`

**Interfaces:**
- Consumes: `ccCloudGLMemoryBudget()`, `ccGLAutomaticBudget` (Task 16).
- Produces `quint64 ccGui::ParamStruct::cloudGPUBudgetBytes;` default 0 (= automatic), key `"cloudGPUBudget"`.
- Window, each paint: limit = setting, or when 0 `ccGLAutomaticBudget(glFunc)` (computed once per process, then kept); `ccCloudGLMemoryBudget().setLimit(limit)`.
- Dialog row after "Points drawn while moving": `QLabel` `GPU memory budget for clouds`; `QDoubleSpinBox` `cloudGPUBudgetDoubleSpinBox`, suffix ` GiB`, 1 decimal, minimum 0, maximum 1024, special value text `automatic` at 0.
  - The slot stores `round(val × 2^30)` bytes; `refresh()` shows bytes / 2^30.

- [ ] **Step 1: Write the failing tests**: `budgetDefaultIsAutomatic`, `budgetPersists` (6 GiB round trip), `dialogShowsAutomaticAtZero` (special text shown), `dialogAppliesBudget` (set 4.0, `apply()`, bytes = 4 × 2^30).
- [ ] **Step 2: Run** `ctest … -R TestDisplaySettingsDlg`. Expected: FAIL.
- [ ] **Step 3: Implement** the field, persistence, dialog row and window line.
- [ ] **Step 4: Run** the full suite, all GL tests with zero skipped. Expected: all pass.
- [ ] **Step 5: Commit** `feat: display setting for the GPU memory budget of clouds (#71)` with the changed paths.

### Controller step after Task 18 (not an implementer task)
- Owner: a budget below the cloud size on the owner's scene; the cloud moves and draws with bounded frames.
- File the spec "Follow-up tickets to file" list, each with the `follow-up` label.
- Already filed: #75 "Point cloud draw: the visibility attribute array stays enabled after each chunk draw".
- Tickets close only after the owner sees the result and says so.

## Glossary
- **Old path**: today's cloud draw code; the reference image of every image test.
- **Cached path**: a draw from the per-cloud GPU cache; the path that Tasks 6, 9, 10, 15 and 17 add to.
- **Stride-decimated draw**: a draw of every n-th point through the attribute stride; it serves `decimStep` and the moving level 0.
- **Index map**: the point list of one LOD pass; with the cache it is the only data sent per pass.
- **Block**: 65,536 points in cloud order with one box; the unit of the cull.
- **Clip space**: coordinates after the projection; the cull tests the box corners there.
- **Failed mark**: the state that keeps a cloud off the cached path until a stamp value changes.
- **Resident**: all points of a cloud in GPU buffers; the state the budget allows or refuses.
- **Generation**: a counter that grows when the budget limit drops; it tells a cache to reserve again.
- **PBO**: a GL buffer that takes `glReadPixels` data with no wait; the auto-pick reads it later.
- **GL query**: a GL object that tells when the GPU passed a command; it makes the PBO read safe.
- **Share group**: the GL contexts that see the same buffers; a slot built in another group is not fresh.
- **Switch**: an environment variable that turns one change off; it gives "before" and "after" from one build.
