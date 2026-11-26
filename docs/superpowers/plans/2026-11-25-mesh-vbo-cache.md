# Mesh GPU Buffer Cache Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A mesh on the shader path keeps its own GPU buffers and does no per-vertex CPU work on an unchanged frame.

**Architecture:**
- Change stamps mark each source. A per-mesh cache compares stamps and rebuilds only stale buffers.
- A vertex cache per `ccMesh` and an index cache per `ccGenericMesh` hold `QOpenGLBuffer` objects.
- `drawMeOnly` gets one branch before the chunk loop. The chunk loop stays as the per-frame shader path.

**Tech Stack:** C++17, Qt 6 (`QOpenGLFunctions_2_1`, `QOpenGLBuffer`, Qt Test), OpenMP, CMake + Ninja, CTest, MSVC 2022.

**Spec:** `docs/superpowers/specs/2026-11-25-mesh-vbo-cache-design.md`
- The spec is binding. Its "Decisions" section holds owner rulings.
- Line numbers in this plan refer to the tree at commit `52ce9ceb`.

## Rulings made after the spec review

- **C1, color override order.** Ruled 2026-11-25 by the owner: apply the fix.
  - The evaluation also resolves the override flags (`:429`–`:433`). State setup still sets `defaultColor`.
  - Reason: `:497` reads `glParams.showColors` to choose the program attributes, before state setup runs.

## Global Constraints

- Platform: Windows release build is the target. Tests and timings run on Windows.
- Other platforms and debug builds must compile. They use the serial fill.
- OpenGL: `QOpenGLFunctions_2_1`, compatibility profile, GLSL `#version 120`. No VAO.
- All GL calls stay on the thread of the current GL context. Workers never call GL.
- Threads: OpenMP only. Guard: `#if defined(_OPENMP) && !defined(_DEBUG)`.
- No new external dependency.
- No change to the point-cloud draw path. No change to the `glBegin` fallback path.
- No override of `prepareDisplayForRefresh` for the cache.
- The cache frees a GL buffer only through its `QOpenGLBuffer`. No direct `glDeleteBuffers` call.
- A cache destructor never makes a context current.
- All index buffers use `GL_UNSIGNED_INT`.
- `GL_ARRAY_BUFFER` and `GL_ELEMENT_ARRAY_BUFFER` bindings are 0 after each upload and each cached draw.
- Generic code lives outside `ccGenericMesh`: stamp, sequence, block loop, buffer slot.
- No machine-specific path in a tracked file. This plan writes the Qt location as `<QT_ROOT>`.
- Build directory: `build/` inside the worktree. `.gitignore:107` already ignores it.
- Reachability: the cached path sits behind `ccGenericMesh::SetGLCacheEnabled`. Its default stays `false` until Task 14.
  - The spec default is on. Task 14 sets it.
- TDD: each task that changes behaviour starts with a failing test.
- A correctness fix never rides in a performance commit.
- Commits:
  - New files: `git add -- <paths>` with explicit paths. Never `git add -A` or `git add .`.
  - Commit: `git commit -m "<msg>" -- <paths>`. The message says why.
  - Each message ends with these two lines:
    - `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`
    - `Claude-Session: https://claude.ai/code/session_01Bcj8XzadpZYszDpY4L3Fgc`
- The plan's tasks file no tickets. The orchestrator files the spec's follow-up tickets.
- Reference code (Blender, Qt sources) is reference only. Copy no line of it.
- Model tiers:
  - Fable: code whose design and code cannot be separated, and verdicts.
  - Opus: code with a fixed interface and a fixed test.
  - Sonnet: builds, test runs, file moves, measurements.
- Commands run from a shell with the MSVC x64 environment loaded.
  - Configure: `cmake --preset win-release`
  - Build: `cmake --build --preset win-release --target <target>`
  - Test: `ctest --preset win-release -R <regex> --output-on-failure`

## Review Focus

- **Primitive rebuild.** `ccGenericPrimitive::setDrawingPrecision` rebuilds tables directly; the next frame must show the new shape. Test in Task 13.
- **Cloud draw after a cached mesh draw.** The vertex cloud draws with its own VBOs; its picture must not change. Test in Task 10.
- **Parent shrinks under a sub-mesh.** A global triangle number past the parent size must use the per-frame path. Tests in Tasks 6 and 11.
- **Missing per-triangle data.** A negative or too-large normal or texture index must not read out of range. Test in Task 6.
- **GL state modes.** Stipple, a clip plane and a GL transformation must give the same picture on both paths. Test in Task 10.

## File Structure

- Create `libs/qCC_db/include/ccChangeStamp.h`, `libs/qCC_db/src/ccChangeStamp.cpp`: stamp type and process-wide sequence.
- Create `libs/qCC_db/include/ccParallelBlocks.h`: block loop, header only.
- Create `libs/qCC_db/include/ccGLBufferSlot.h`, `libs/qCC_db/src/ccGLBufferSlot.cpp`: one cached GL buffer with its bookkeeping.
- Create `libs/qCC_db/include/ccMeshBufferFill.h`, `libs/qCC_db/src/ccMeshBufferFill.cpp`: CPU fills and source checks. No GL.
- Create `libs/qCC_db/include/ccMeshGLCache.h`, `libs/qCC_db/src/ccMeshGLCache.cpp`: vertex cache and index cache.
- Modify `libs/qCC_db/include/ccGenericMesh.h`, `libs/qCC_db/src/ccGenericMesh.cpp`: evaluation, frame order, switch, buffer life.
- Modify `ccMesh`, `ccSubMesh`, `ccGenericPrimitive`, `ccCoordinateSystem`, `ccPointCloud`, `ccScalarField`, `ccColorScale` (`.h` and `.cpp`): stamps and touch sites.
- Modify `libs/qCC_db/include/CMakeLists.txt`, `libs/qCC_db/src/CMakeLists.txt`: list each new file.
- Modify `libs/qCC_db/CMakeLists.txt`: add the test directory.
- Create `libs/qCC_db/test/`: `CMakeLists.txt`, test sources, `GLTestHarness.h`.
- Modify `libs/CCAppCommon/ui/displaySettingsDlg.ui`: tooltip.
- Modify `.gitignore`: one line.

---

### Task 1: Build and test scaffold for qCC_db

**Tier:** Sonnet.

**Files:**
- Modify: `.gitignore`
- Modify: `libs/qCC_db/CMakeLists.txt`
- Create: `libs/qCC_db/test/CMakeLists.txt`
- Create: `libs/qCC_db/test/TestQccDbSmoke.cpp`
- Create (untracked): `CMakeUserPresets.json`

**Interfaces:**
- Produces: presets `win-release` (configure, build, test). Test pattern for later tasks.

- [ ] **Step 1: Add `CMakeUserPresets.json` to `.gitignore`**
  - Verify: `git check-ignore CMakeUserPresets.json` prints the name.

- [ ] **Step 2: Write the untracked `CMakeUserPresets.json`**
  - Replace `<QT_ROOT>` with the local Qt 6 directory that holds `lib/cmake/Qt6`.

```json
{
  "version": 3,
  "configurePresets": [{
    "name": "win-release",
    "generator": "Ninja",
    "binaryDir": "${sourceDir}/build",
    "cacheVariables": {
      "CMAKE_BUILD_TYPE": "Release",
      "CMAKE_PREFIX_PATH": "<QT_ROOT>",
      "BUILD_TESTING": "ON",
      "OPTION_BUILD_CCVIEWER": "OFF",
      "CMAKE_RUNTIME_OUTPUT_DIRECTORY": "${sourceDir}/build/bin"
    }
  }],
  "buildPresets": [{ "name": "win-release", "configurePreset": "win-release" }],
  "testPresets": [{
    "name": "win-release",
    "configurePreset": "win-release",
    "environment": { "PATH": "${sourceDir}/build/bin;<QT_ROOT>/bin;$penv{PATH}" }
  }]
}
```

  - Leave every `PLUGIN_*` option at its default. All are `OFF` except `PLUGIN_IO_QCORE`.
  - `CMAKE_RUNTIME_OUTPUT_DIRECTORY` puts every DLL beside the test programs. This is believed, not measured.
  - If Step 6 fails with a missing DLL, list each DLL directory in the test preset `PATH` instead.

- [ ] **Step 3: Write the failing test `TestQccDbSmoke.cpp`**

```cpp
void TestQccDbSmoke::newCloudIsEmpty()
{
	ccPointCloud cloud("smoke");
	QCOMPARE(cloud.size(), 0u);
}
```

- [ ] **Step 4: Run configure; expect the test target to be absent**
  - Run: `cmake --preset win-release` then `cmake --build --preset win-release --target TestQccDbSmoke`
  - Expected: FAIL, unknown target `TestQccDbSmoke`.

- [ ] **Step 5: Add the test target**
  - `libs/qCC_db/CMakeLists.txt`: `if ( BUILD_TESTING ) add_subdirectory( test ) endif()`, as `libs/qCC_io/CMakeLists.txt` does.
  - `libs/qCC_db/test/CMakeLists.txt`: follow `libs/qCC_io/test/CMakeLists.txt`.
  - Link `QCC_DB_LIB` and `Qt6::Test`. Set `AUTOMOC ON` on the test target.
  - Register with `add_test( NAME TestQccDbSmoke COMMAND TestQccDbSmoke )`.

- [ ] **Step 6: Run the test**
  - Run: configure, build `TestQccDbSmoke`, then `ctest --preset win-release -R TestQccDbSmoke --output-on-failure`
  - Expected: `100% tests passed, 0 tests failed out of 1`.

- [ ] **Step 7: Commit**
  - Paths: `.gitignore libs/qCC_db/CMakeLists.txt libs/qCC_db/test/CMakeLists.txt libs/qCC_db/test/TestQccDbSmoke.cpp`
  - Message subject: `test: stand up a qCC_db test target`

---

### Task 2: Change stamp and process-wide sequence

**Tier:** Fable.

**Files:**
- Create: `libs/qCC_db/include/ccChangeStamp.h`, `libs/qCC_db/src/ccChangeStamp.cpp`
- Modify: `libs/qCC_db/include/CMakeLists.txt`, `libs/qCC_db/src/CMakeLists.txt`, `libs/qCC_db/test/CMakeLists.txt`
- Create: `libs/qCC_db/test/TestChangeStamp.cpp`
- Create: `libs/qCC_db/test/StampSequenceProbe.h`, `libs/qCC_db/test/StampSequenceProbe.cpp`

**Interfaces:**
- Produces:

```cpp
//! Next value of the one process-wide sequence. Never 0. Defined in ccChangeStamp.cpp only.
QCC_DB_LIB_API std::uint64_t ccNextChangeStampValue();

class ccChangeStamp
{
  public:
	ccChangeStamp();                                // takes a new value
	ccChangeStamp(const ccChangeStamp&);            // takes a new value
	ccChangeStamp(ccChangeStamp&&) noexcept;        // takes a new value
	ccChangeStamp& operator=(const ccChangeStamp&); // target takes a new value
	ccChangeStamp& operator=(ccChangeStamp&&) noexcept; // target takes a new value
	inline void touch() noexcept;                   // any thread
	QCC_DB_LIB_API std::uint64_t current();         // GUI thread only

  private:
	std::atomic<bool>          m_dirty;
	std::atomic<std::uint64_t> m_value;
};
```

- [ ] **Step 1: Write the failing tests in `TestChangeStamp.cpp`**

```cpp
void TestChangeStamp::twoNewStampsDiffer()
{
	ccChangeStamp a, b;
	QVERIFY(a.current() != b.current());
}
void TestChangeStamp::currentIsStableWithoutTouch()
{
	ccChangeStamp a;
	QCOMPARE(a.current(), a.current());
}
void TestChangeStamp::touchGivesANewLargerValue()
{
	ccChangeStamp a;
	const auto v0 = a.current();
	a.touch(); a.touch();
	const auto v1 = a.current();
	QVERIFY(v1 > v0);
	QCOMPARE(a.current(), v1);
}
void TestChangeStamp::copyAndMoveGiveTheTargetANewValue()
{
	ccChangeStamp a;
	const auto va = a.current();
	ccChangeStamp b(a);            QVERIFY(b.current() != va);
	ccChangeStamp c(std::move(a)); QVERIFY(c.current() != va);
	ccChangeStamp d; const auto vd = d.current();
	d = b;            const auto vd1 = d.current(); QVERIFY(vd1 != vd && vd1 != b.current());
	d = std::move(c); QVERIFY(d.current() != vd1);
}
void TestChangeStamp::sequenceIsSharedAcrossLibraries()
{
	const auto a = ccNextChangeStampValue();
	const auto b = probeNextChangeStampValue(); // from the second library
	const auto c = ccNextChangeStampValue();
	QVERIFY(a < b && b < c);
}
void TestChangeStamp::noTouchIsLostUnderContention()
{
	// 8 writer threads, 100000 touch() calls each, on one stamp.
	// The main thread calls current() in a loop while the writers run.
	// After join: v = current(). Then touch() once from a worker thread.
	// Then: QVERIFY(stamp.current() > v);
	// Also: each value read during the run is >= the value read before it.
}
```

  - `StampSequenceProbe` is a `SHARED` library. It exports `std::uint64_t probeNextChangeStampValue()`.
  - The probe function only returns `ccNextChangeStampValue()`.

- [ ] **Step 2: Run; expect a compile failure**
  - Run: build target `TestChangeStamp`
  - Expected: FAIL, `ccChangeStamp.h` not found.

- [ ] **Step 3: Implement `ccChangeStamp`**
  - The counter is a `static std::atomic<std::uint64_t>` in `ccChangeStamp.cpp`. It starts at 1.
  - `touch()`: `m_dirty.store(true, std::memory_order_release)`. No test before the store.
  - `current()`: `m_dirty.exchange(false, std::memory_order_acq_rel)`; when it returns true, store the next sequence value.
  - `current()` asserts the GUI thread when `QCoreApplication::instance()` is not null.
  - The header includes no Qt header.

- [ ] **Step 4: Run the tests**
  - Run: `ctest --preset win-release -R TestChangeStamp --output-on-failure`
  - Expected: `100% tests passed`.

- [ ] **Step 5: Review gate (Fable)**
  - Compare the two memory orders with spec section "Change detection". `touch()` and `current()` each exist in one place.

- [ ] **Step 6: Commit**
  - Message subject: `feat: add a change stamp with one process-wide sequence`

---

### Task 3: Parallel block loop

**Tier:** Opus.

**Files:**
- Create: `libs/qCC_db/include/ccParallelBlocks.h`
- Modify: `libs/qCC_db/include/CMakeLists.txt`, `libs/qCC_db/test/CMakeLists.txt`
- Create: `libs/qCC_db/test/TestParallelBlocks.cpp`

**Interfaces:**
- Produces:

```cpp
namespace ccParallel
{
	enum class Mode { Parallel, Serial };
	constexpr std::size_t DefaultBlockSize = 65536;

	//! Calls fn(begin, end) once per block of [0, count). Blocks do not overlap.
	template <class Fn>
	void ForBlocks(std::size_t count, std::size_t blockSize, Fn&& fn, Mode mode = Mode::Parallel);
}
```

- [ ] **Step 1: Write the failing tests**

```cpp
void TestParallelBlocks::everyIndexIsVisitedOnce_data()
{
	QTest::addColumn<quint64>("count");
	QTest::newRow("zero")      << quint64(0);
	QTest::newRow("one")       << quint64(1);
	QTest::newRow("one block") << quint64(65536);
	QTest::newRow("ragged")    << quint64(65536 * 3 + 17);
}
void TestParallelBlocks::everyIndexIsVisitedOnce()
{
	QFETCH(quint64, count);
	for (auto mode : {ccParallel::Mode::Parallel, ccParallel::Mode::Serial})
	{
		std::vector<unsigned char> hits(count, 0);
		ccParallel::ForBlocks(count, ccParallel::DefaultBlockSize,
		    [&](std::size_t b, std::size_t e) { QVERIFY(b < e); for (auto i = b; i < e; ++i) ++hits[i]; }, mode);
		QVERIFY(std::all_of(hits.begin(), hits.end(), [](unsigned char h) { return h == 1; }));
	}
}
```

- [ ] **Step 2: Run; expect a compile failure** (`ccParallelBlocks.h` not found).

- [ ] **Step 3: Implement `ForBlocks`**
  - The loop variable is an `int` block number.
  - The pragma guard is `#if defined(_OPENMP) && !defined(_DEBUG)`.
  - `Mode::Serial` runs the same blocks in order on the calling thread.
  - `assert` that the block count fits an `int`.

- [ ] **Step 4: Run** `ctest --preset win-release -R TestParallelBlocks`. Expected: `100% tests passed`.

- [ ] **Step 5: Commit**
  - Message subject: `feat: add a block loop for parallel buffer fills`

---

### Task 4: Stamps on cloud, scalar field and color scale

**Tier:** Opus.

**Files:**
- Modify: `libs/qCC_db/include/ccPointCloud.h`, `libs/qCC_db/src/ccPointCloud.cpp`
- Modify: `libs/qCC_db/include/ccScalarField.h`, `libs/qCC_db/src/ccScalarField.cpp`
- Modify: `libs/qCC_db/include/ccColorScale.h`, `libs/qCC_db/src/ccColorScale.cpp`
- Create: `libs/qCC_db/test/TestSourceStamps.cpp`

**Interfaces:**
- Consumes: `ccChangeStamp` (Task 2).
- Produces (members are `mutable`; accessors are `const`):
  - `ccChangeStamp& ccPointCloud::pointsStamp() const`
  - `ccChangeStamp& ccPointCloud::colorsStamp() const`
  - `ccChangeStamp& ccPointCloud::normalsStamp() const`
  - `ccChangeStamp& ccScalarField::changeStamp() const`
  - `ccChangeStamp& ccColorScale::changeStamp() const`

- [ ] **Step 1: Write the failing tests**
  - One data-driven test per class. Each row is one touch site.
  - Each row asserts: the named stamp changes, and each other stamp of the object keeps its value.

```cpp
// Shape of each row's check:
const auto before = cloud.colorsStamp().current();
cloud.colorsHaveChanged();
QVERIFY(cloud.colorsStamp().current() != before);
```

  - `ccPointCloud` rows that touch one stamp:
    - `pointsHaveChanged` → points. `colorsHaveChanged` → colors. `normalsHaveChanged` → normals.
    - `notifyGeometryUpdate` → points only. `translate` → points only. `scale` → points only.
  - `ccPointCloud` rows that touch all three stamps:
    - `append`, `unallocateNorms`, `unallocateColors`, `swapPoints`, `addScalarField`.
  - `ccPointCloud` rows that touch no stamp:
    - `setDisplay`, `removeFromDisplay`, and the `releaseVBOs` call at `ccPointCloud.cpp:3561`.
  - `ccScalarField` rows, each changes the stamp:
    - `setColorScale` (new scale), `setColorRampSteps`, `computeMinAndMax`, `setMinDisplayed`, `setMaxDisplayed`.
    - `setSaturationStart`, `setSaturationStop`, `setLogScale`, `setSymmetricalScale`, `showNaNValuesInGrey`, `alwaysShowZero`.
    - `fromFile` (round trip through a file).
  - `ccScalarField` rows that keep the stamp: `setValue` alone; `setModificationFlag(false)`.
  - `ccScalarField`: `copyTakesANewValue` — `ccScalarField b(a); QVERIFY(b.changeStamp().current() != a.changeStamp().current());`
  - `ccColorScale` rows, each changes the stamp:
    - `update`, `insert`, `clear`, `remove`, `setAbsolute`, `setRelative`.
  - `twoNewSourcesDiffer`: two new clouds, two new SFs, two new scales hold different values.

- [ ] **Step 2: Run; expect a compile failure** (`pointsStamp` is not a member).

- [ ] **Step 3: Add the stamps and the touch calls**
  - `ccPointCloud.h:167`–`:181`: each of the three inline notices touches its stamp.
  - `ccPointCloud::notifyGeometryUpdate` (`ccPointCloud.cpp:693`): touch points.
  - Touch all three stamps at each call site: `ccPointCloud.cpp:1277`, `:1289`, `:1302`, `:2792`, `:5736`.
  - Put no touch inside `releaseVBOs`. Put no touch at `:706`, `:3561`, `:6328`.
  - `ccScalarField`: add private `void markModified()`. It sets `m_modified = true` and touches the stamp.
  - Replace each `m_modified = true` statement in `ccScalarField.cpp` with `markModified()`.
    - Lines: `:131`, `:142`, `:156`, `:217`, `:267`, `:273`, `:279`, `:292`, `:305`, `:317`, `:704`, `:743`, `:749`.
  - `ccScalarField` copy constructor (`ccScalarField.cpp:50`): the stamp member default-constructs. Do not copy it.
  - `ccColorScale`: touch in `update` (`:134`), `insert` (`:83`), `clear` (`:101`), `remove` (`:114`), `setAbsolute` (`:373`), `setRelative` (`ccColorScale.h:172`).

- [ ] **Step 4: Run** `ctest --preset win-release -R TestSourceStamps`. Expected: `100% tests passed`.

- [ ] **Step 5: Commit**
  - Message subject: `feat: stamp cloud, scalar field and color scale changes`

---

### Task 5: Stamps on mesh, sub-mesh and primitives

**Tier:** Opus.

**Files:**
- Modify: `libs/qCC_db/include/ccGenericMesh.h`
- Modify: `libs/qCC_db/include/ccMesh.h`, `libs/qCC_db/src/ccMesh.cpp`
- Modify: `libs/qCC_db/include/ccSubMesh.h`, `libs/qCC_db/src/ccSubMesh.cpp`
- Modify: `libs/qCC_db/src/ccGenericPrimitive.cpp`, `libs/qCC_db/src/ccCoordinateSystem.cpp`
- Create: `libs/qCC_db/test/TestMeshStamps.cpp`

**Interfaces:**
- Consumes: `ccChangeStamp` (Task 2).
- Produces:
  - `ccChangeStamp& ccMesh::trianglesStamp() const`
  - `ccChangeStamp& ccMesh::triNormalsStamp() const`
  - `ccChangeStamp& ccMesh::texCoordsStamp() const`
  - `ccChangeStamp& ccSubMesh::subMeshStamp() const`
  - `virtual void ccGenericMesh::notifyMeshDataChanged()` — public; default does nothing.
    - `ccMesh` override touches its three stamps. `ccSubMesh` override touches its one stamp.

- [ ] **Step 1: Write the failing tests**
  - Same row shape as Task 4. One row per writer below.
  - Triangles stamp rows:
    - `addTriangle`, `resize`, `swapTriangles`, `shiftTriangleIndexes`, `flipTriangles`, `merge`.
    - `createNewMeshFromSelection` (with removal), `fromFile_MeOnly` (round trip through a `QBuffer`-backed file).
    - `mergeDuplicatedVertices`, `ccGenericPrimitive::setDrawingPrecision` on a `ccSphere`.
  - Triangle-normals stamp rows:
    - `setTriNormsTable`, `computePerTriangleNormals` (new table), `computePerTriangleNormals` (existing table).
    - `transformTriNormals` (through `applyGLTransformation_recursive`), `removePerTriangleNormalIndexes`.
    - `invertPerTriangleNormals`, `invertNormals`, `addTriangleNormalIndexes`, `setTriangleNormalIndexes`.
    - `resize`, `swapTriangles`, `merge`, `fromFile_MeOnly`, `ccGenericPrimitive::setDrawingPrecision`.
  - Texture-coordinates stamp rows:
    - `setTexCoordinatesTable`, `removePerTriangleTexCoordIndexes`, `addTriangleTexCoordIndexes`, `setTriangleTexCoordIndexes`.
    - `resize`, `swapTriangles`, `merge`, `fromFile_MeOnly`.
  - Sub-mesh stamp rows:
    - `clear`, `addTriangleIndex(unsigned)`, `addTriangleIndex(unsigned, unsigned)`, `setTriangleIndex`, `resize`.
    - `createNewSubMeshFromSelection` with removal (source sub-mesh), `setAssociatedMesh`, `fromFile_MeOnly`.
  - Rows that keep every mesh stamp:
    - `notifyGeometryUpdate`, `refreshBB`, `getOwnBB`, `setAssociatedCloud`.
  - `notifyMeshDataChanged`: changes all three `ccMesh` stamps; changes the `ccSubMesh` stamp.

- [ ] **Step 2: Run; expect a compile failure** (`trianglesStamp` is not a member).

- [ ] **Step 3: Add the stamps and the touch calls**
  - Each writer gets one touch call, after its last write.
  - Writers of `m_triVertIndexes`:
    - `ccMesh.cpp`: `addTriangle` `:1527`, `resize` `:1552`, `swapTriangles` `:1588`, `shiftTriangleIndexes` `:2102`, `flipTriangles` `:2112`.
    - `ccMesh.cpp`: `merge` `:1127`, `createNewMeshFromSelection` `:1627` (in-place write `:2036`), `fromFile_MeOnly` `:2575`.
    - `ccMesh.cpp`: `subdivide` in-place writes `:3347`–`:3408`; `mergeDuplicatedVertices` in-place writes near `:3676`.
    - `ccGenericPrimitive.cpp:285`, `:321`; `ccCoordinateSystem.cpp:149`.
  - Writers of `m_triNormals` or `m_triNormalIndexes`:
    - `ccMesh.cpp`: `computePerTriangleNormals` `:265` (also `:297`, `:312`), `setTriNormsTable` `:419`, `transformTriNormals` `:496`.
    - `ccMesh.cpp`: `merge` `:1249`, `:1261`; `resize` `:1579`; `swapTriangles` `:1603`; `createNewMeshFromSelection` `:2040`.
    - `ccMesh.cpp`: `removePerTriangleNormalIndexes` `:2129`, `invertPerTriangleNormals` `:2163`, `addTriangleNormalIndexes` `:2174`.
    - `ccMesh.cpp`: `setTriangleNormalIndexes` `:2180`, `fromFile_MeOnly` `:2643`.
    - `ccGenericPrimitive.cpp:290`; `ccCoordinateSystem.cpp:155`.
    - Primitive `buildUp` bodies write `m_triNormals->addElement` in `ccBox`, `ccCone`, `ccDisc`, `ccExtru`, `ccPlane`, `ccTorus`.
      - One touch covers them: `ccGenericPrimitive::updateRepresentation` (`ccGenericPrimitive.cpp:225`) calls `notifyMeshDataChanged()` after `buildUp()`.
  - Writers of `m_texCoords` or `m_texCoordIndexes`:
    - `ccMesh.cpp`: `merge` `:1359`, `:1375`, `:1387`; `resize` `:1570`; `swapTriangles` `:1599`; `createNewMeshFromSelection` `:2048`.
    - `ccMesh.cpp`: `setTexCoordinatesTable` `:2228`, `removePerTriangleTexCoordIndexes` `:2283`, `addTriangleTexCoordIndexes` `:2288`.
    - `ccMesh.cpp`: `setTriangleTexCoordIndexes` `:2294`, `fromFile_MeOnly` `:2612`.
  - `ccMesh::cloneMesh` writes the clone's tables (`ccMesh.cpp:761`, `:826`). The clone is a new object; it needs no touch.
  - Writers of `ccSubMesh::m_triIndexes`:
    - `ccSubMesh.cpp`: `setAssociatedMesh` `:46`, `createNewSubMeshFromSelection` `:276`–`:279` and `:310`.
    - `ccSubMesh.cpp`: `clear` `:432`, `addTriangleIndex` `:441` and `:458`, `setTriangleIndex` `:488`, `resize` `:509`, `fromFile_MeOnly` `:611`.
  - `ccMesh` does not override `notifyGeometryUpdate`. `setAssociatedCloud` gets no touch.
  - Before the commit, search each member name again in `libs/qCC_db`. Each write found is in the lists above.

- [ ] **Step 4: Run** `ctest --preset win-release -R TestMeshStamps`. Expected: `100% tests passed`.

- [ ] **Step 5: Commit**
  - Message subject: `feat: stamp mesh and sub-mesh table changes`

---

### Task 6: CPU fills and source checks

**Tier:** Fable.

**Files:**
- Create: `libs/qCC_db/include/ccMeshBufferFill.h`, `libs/qCC_db/src/ccMeshBufferFill.cpp`
- Modify: `libs/qCC_db/include/CMakeLists.txt`, `libs/qCC_db/src/CMakeLists.txt`, `libs/qCC_db/test/CMakeLists.txt`
- Create: `libs/qCC_db/test/TestMeshBufferFill.cpp`
- Create: `libs/qCC_db/test/MeshFixtures.h` (test meshes shared with later tasks)

**Interfaces:**
- Consumes: `ccParallel::ForBlocks`, `ccParallel::Mode` (Task 3).
- Produces (all `QCC_DB_LIB_API`, namespace `ccMeshBufferFill`):

```cpp
enum class Layout { Indexed, Expanded };

// Expanded set: 3 entries per triangle of the parent ccMesh. Triangle t owns 3t, 3t+1, 3t+2.
void FillExpandedPositions(const ccMesh& parent, const ccPointCloud& cloud, PointCoordinateType* dst, ccParallel::Mode mode); // 9 per triangle
void FillExpandedRGBA(const ccMesh& parent, const ccPointCloud& cloud, ColorCompType* dst, ccParallel::Mode mode);            // 12 per triangle

// parent == nullptr: indexed set, one entry per cloud vertex. Otherwise: expanded set.
void FillSFColors(const ccMesh* parent, const ccPointCloud& cloud, const ccScalarField& sf, ColorCompType* dst, ccParallel::Mode mode);   // 3 per entry
void FillVertexNormalIndexes(const ccMesh* parent, const ccPointCloud& cloud, float* dst, ccParallel::Mode mode);                        // 1 per entry

void FillTriNormalIndexes(const ccMesh& parent, float* dst, ccParallel::Mode mode); // 3 per triangle
void FillTexCoords(const ccMesh& parent, float* dst, ccParallel::Mode mode);        // 6 per triangle

// Index buffers. For a ccMesh, g == t. For a ccSubMesh, g == getTriGlobalIndex(local).
void FillSubMeshTriangles(const ccSubMesh& sub, Layout layout, unsigned* dst, ccParallel::Mode mode); // 3 per local triangle
void FillWire(const ccGenericMesh& mesh, Layout layout, unsigned* dst, ccParallel::Mode mode);        // 6 per triangle

//! Largest cloud vertex number used by the mesh's triangles. False when the mesh is empty.
bool MaxVertexIndex(const ccGenericMesh& mesh, unsigned& maxIndex, ccParallel::Mode mode);
//! Largest global triangle number of a sub-mesh. False when the sub-mesh is empty.
bool MaxGlobalTriangleIndex(const ccSubMesh& sub, unsigned& maxIndex, ccParallel::Mode mode);

enum Need : unsigned { NeedRGBA = 1, NeedVertexNormals = 2, NeedSF = 4, NeedTriNormals = 8, NeedTexCoords = 16, NeedExpanded = 32 };
enum class SourceCheck { Ok, ShortColors, ShortNormals, ShortSF, ShortTriNormalIndexes, ShortTexCoordIndexes, SubMeshTriangleOutOfRange, VertexOutOfRange };

//! O(1). maxVertexIndex and maxGlobalTriangle come from the two functions above.
SourceCheck CheckSources(const ccGenericMesh& mesh, const ccPointCloud& cloud, const ccScalarField* sf,
                         unsigned needs, unsigned maxVertexIndex, unsigned maxGlobalTriangle);
```

- [ ] **Step 1: Write the failing tests**
  - `MeshFixtures.h` builds: a grid mesh of N triangles with shared vertices; RGBA; one SF; vertex normals.
  - It also builds per-triangle normals, texture coordinates, and a sub-mesh of every third triangle.
  - Reference: each test computes the expected array with a plain serial loop in the test file.
    - The loop uses the same accessors and order as `ccGenericMesh.cpp:609`–`:735` with `decimStep == 1`.

```cpp
void TestMeshBufferFill::parallelEqualsSerial_data(); // one row per fill function and layout
void TestMeshBufferFill::parallelEqualsSerial()
{
	// N = 65536 * 2 + 5 triangles, so the last block is ragged.
	// QVERIFY(memcmp(parallelOut.data(), serialOut.data(), byteCount) == 0);
}
void TestMeshBufferFill::expandedEqualsPerFrameReference(); // positions, RGBA, SF, vertex normals, tri normals, tex coords
void TestMeshBufferFill::indexedTrianglesGiveTheSameTriangleList()
{
	// For each triangle t and corner c:
	// QCOMPARE(cloudPoint(indexed[3 * t + c]), expandedPosition(3 * t + c));
}
void TestMeshBufferFill::subMeshIndexesMatchParent()
{
	// Indexed:  QCOMPARE(dst[3 * l + c], parent.getTriangleVertIndexes(g)->i[c]);
	// Expanded: QCOMPARE(dst[3 * l + c], 3 * g + c);
}
void TestMeshBufferFill::wireHasEdges12_23_31(); // 6 entries per triangle, both layouts, mesh and sub-mesh
void TestMeshBufferFill::badTriNormalIndexGivesCodeZero()
{
	// Rows: index -1; index == table size; index == table size + 7.
	// QCOMPARE(dst[3 * t + c], 0.0f);
}
void TestMeshBufferFill::badTexCoordIndexGivesZeroZero(); // same rows; QCOMPARE both floats with 0.0f
void TestMeshBufferFill::nullSFColorGivesLightGrey();     // NaN value, grey display on: ccColor::lightGreyRGB
void TestMeshBufferFill::sourceChecks_data()
{
	// short RGBA table            -> ShortColors
	// short normals table         -> ShortNormals
	// short SF                    -> ShortSF
	// short m_triNormalIndexes    -> ShortTriNormalIndexes
	// short m_texCoordIndexes     -> ShortTexCoordIndexes
	// triangle vertex == cloud size -> VertexOutOfRange
	// sub-mesh g == parent size   -> SubMeshTriangleOutOfRange
	// complete fixture            -> Ok
}
void TestMeshBufferFill::maxVertexIndexMatchesScan();
```

- [ ] **Step 2: Run; expect a compile failure** (`ccMeshBufferFill.h` not found).

- [ ] **Step 3: Implement the fills and checks**
  - Each fill takes raw pointers before the loop. Workers copy no `std::shared_ptr`.
  - Workers read triangles through `const ccMesh*` and the const `getTriangleVertIndexes` (`ccMesh.cpp:1612`).
  - Workers do not call `_getTriangle`, `getNextTriangle` or `ccSubMesh::getTriangleVertIndexes`.
  - Each worker copies the 3 bytes of `getValueColor` at once.
  - A normal index is `static_cast<float>(compressedNormal)`.
  - The fill length is the cloud size or the triangle count. It is never a source's own size.
  - `MaxVertexIndex` and `MaxGlobalTriangleIndex`: one maximum per block, then a serial maximum over blocks.
  - No `static` fill buffer.
  - Add `static_assert(sizeof(PointCoordinateType) == sizeof(float))`.

- [ ] **Step 4: Run** `ctest --preset win-release -R TestMeshBufferFill`. Expected: `100% tests passed`.

- [ ] **Step 5: Commit**
  - Message subject: `feat: add parallel CPU fills and source checks for mesh buffers`

---

### Task 7: Offscreen GL harness and per-frame reference images

**Tier:** Fable.

**Files:**
- Create: `libs/qCC_db/test/GLTestHarness.h`, `libs/qCC_db/test/GLTestHarness.cpp`
- Create: `libs/qCC_db/test/TestMeshDrawPaths.cpp`
- Modify: `libs/qCC_db/include/ccGenericMesh.h`, `libs/qCC_db/src/ccGenericMesh.cpp`
- Modify: `libs/qCC_db/test/CMakeLists.txt`

**Interfaces:**
- Produces in `ccGenericMesh` (public):

```cpp
enum class DrawPath { None, Cached, PerFrameShader, Fallback };
DrawPath lastDrawPath() const; // path of the last drawMeOnly that reached a draw call
```

- Produces in `GLTestHarness`:

```cpp
class GLTestHarness
{
  public:
	//! False when no 2.1 compatibility context exists.
	bool create(QOpenGLContext* shareWith = nullptr);
	void makeCurrent();
	void doneCurrent();
	CC_DRAW_CONTEXT& context();           // drawingFlags = CC_DRAW_3D; display = nullptr
	QOpenGLFunctions_2_1* gl();
	//! Clears a 256 x 256 FBO, sets an orthographic view on the entity's box, draws, reads back.
	QImage render(ccHObject& entity);
	GLint arrayBufferBinding();
	GLint elementArrayBufferBinding();
};
// In each GL test: if (!h.create()) CC_GL_SKIP();
// CC_GL_SKIP() calls QFAIL when the environment variable CC_TEST_REQUIRE_GL is "1", otherwise QSKIP.
enum class Mode { NoColor, RGB, SF, VertexNormals, TriNormals, Picking, Wire, Texture, ColorOverride, Stipple, ClipPlane, GLTransform };
void applyMode(ccMesh& mesh, CC_DRAW_CONTEXT& ctx, Mode mode);
```

  - `render` writes `<name>.png` into the directory named by `CC_TEST_DUMP_DIR`, when that variable is set.

- [ ] **Step 1: Write the failing tests**

```cpp
void TestMeshDrawPaths::perFramePathDrawsEachMode_data(); // one row per Mode
void TestMeshDrawPaths::perFramePathDrawsEachMode()
{
	// QCOMPARE(mesh.lastDrawPath(), ccGenericMesh::DrawPath::PerFrameShader);
	// QVERIFY(image != blankImage);
}
void TestMeshDrawPaths::fallbackMeshDrawsPointsDuringMotion()
{
	// Mesh with a full vertex visibility table. minLODTriangleCount = 16. Flag CC_LOD_ACTIVATED set.
	// QCOMPARE(mesh.lastDrawPath(), ccGenericMesh::DrawPath::Fallback);
	// QVERIFY(motionImage != stillImage);
}
void TestMeshDrawPaths::bindingsAreZeroAfterPerFrameDraw();
```

- [ ] **Step 2: Run; expect a compile failure** (`lastDrawPath` is not a member).

- [ ] **Step 3: Implement the harness and `lastDrawPath`**
  - `drawMeOnly` records `PerFrameShader` in the `if (prog)` branch and `Fallback` in the `else` branch.
  - The record is one member write. It changes no draw behaviour.

- [ ] **Step 4: Run with the GL requirement on**
  - Run: set `CC_TEST_REQUIRE_GL=1`, then `ctest --preset win-release -R TestMeshDrawPaths --output-on-failure`
  - Expected: `100% tests passed`, 0 skipped.

- [ ] **Step 5: Save the reference images (Sonnet)**
  - Run the test with `CC_TEST_DUMP_DIR=build/mesh-ref/before`.
  - Expected: one PNG per mode in `build/mesh-ref/before`.

- [ ] **Step 6: Commit**
  - Message subject: `test: add an offscreen GL harness for mesh draw paths`

---

### Task 8: One display-flag evaluation with LOD as input

**Tier:** Fable.

**Files:**
- Modify: `libs/qCC_db/include/ccGenericMesh.h`, `libs/qCC_db/src/ccGenericMesh.cpp:271-369`, `:476-486`
- Create: `libs/qCC_db/test/TestMeshDisplayFlags.cpp`

**Interfaces:**
- Produces in `ccGenericMesh` (public, documented as internal):

```cpp
struct DisplayFlags
{
	glDrawParams          glParams;
	bool                  lodEnabled;
	unsigned              decimStep;
	bool                  showWired;
	bool                  visibilityFiltering;
	bool                  applyMaterials;
	bool                  uniqueMaterial;
	bool                  showTextures;
	bool                  showTriNormals;
	bool                  lightIsEnabled;
	bool                  showOverridenColor; // C1
	bool                  entityPickingMode;
	bool                  sfMayHaveHiddenValues;
	ccScalarField::Shared displayedSF;
	ccColorScale::Shared  colorScale;
	bool                  fallBackDisplay;
};
//! No GL call. No registerEntity call. No write to a static.
DisplayFlags evaluateDisplayFlags(const CC_DRAW_CONTEXT& context, ccPointCloud& vertices, bool lodEnabled);
//! Today's rule at :276.
bool lodWanted(const CC_DRAW_CONTEXT& context) const;
```

- [ ] **Step 1: Write the failing tests (no GL)**

```cpp
void TestMeshDisplayFlags::lodOffKeepsWireAndTexture()
{
	// Textured, wired mesh. Context: CC_LOD_ACTIVATED, minLODTriangleCount = 16.
	// const auto a = mesh.evaluateDisplayFlags(ctx, cloud, false);
	// QVERIFY(a.showWired); QVERIFY(a.showTextures); QCOMPARE(a.decimStep, 1u);
	// const auto b = mesh.evaluateDisplayFlags(ctx, cloud, true);
	// QVERIFY(!b.showWired); QVERIFY(!b.showTextures); QVERIFY(b.decimStep > 1u);
}
void TestMeshDisplayFlags::fallbackReasons_data(); // visibility table; two materials shown; SF with hidden values; CC_NO_SHADER
void TestMeshDisplayFlags::fallbackReasons();      // QVERIFY(flags.fallBackDisplay);
void TestMeshDisplayFlags::pickingTurnsOffColorsNormalsAndLight();
void TestMeshDisplayFlags::colorOverrideClearsShowColors()
{
	// QVERIFY(!flags.glParams.showColors); QVERIFY(flags.showOverridenColor);
}
void TestMeshDisplayFlags::evaluationIsRepeatable(); // two calls with equal input give equal output
```

- [ ] **Step 2: Run; expect a compile failure** (`evaluateDisplayFlags` is not a member).

- [ ] **Step 3: Refactor `drawMeOnly`**
  - Move `:276`–`:369` and the `fallBackDisplay` test `:481`–`:486` into `evaluateDisplayFlags`.
  - `s_normalLUTTextureFailed` and `s_globalVBOCreationFailed` become file-scope statics. The evaluation reads them.
  - The `MACRO_FastEntityPicking` early return and `registerEntity` (`:331`) stay in `drawMeOnly`, before the evaluation.
  - `drawMeOnly` calls the evaluation once, with `lodWanted(context)`. This is evaluation B.
  - State setup `:371`–`:473` keeps its GL calls. It reads the flags from the struct.
  - C1: the evaluation sets `showOverridenColor` and clears `glParams.showColors`. State setup still sets `defaultColor = m_tempColor`.

- [ ] **Step 4: Run the unit tests and the GL tests**
  - Run: `ctest --preset win-release -R "TestMeshDisplayFlags|TestMeshDrawPaths" --output-on-failure`
  - Expected: `100% tests passed`.

- [ ] **Step 5: Compare images before and after (Sonnet)**
  - Run `TestMeshDrawPaths` with `CC_TEST_DUMP_DIR=build/mesh-ref/after`.
  - Run `cmake -E compare_files` on each file pair of `before` and `after`.
  - Expected: exit code 0 for every pair.

- [ ] **Step 6: Commit**
  - Message subject: `refactor: evaluate mesh display flags in one function`

---

### Task 9: GL buffer slot, vertex cache and index cache

**Tier:** Fable.

**Files:**
- Create: `libs/qCC_db/include/ccGLBufferSlot.h`, `libs/qCC_db/src/ccGLBufferSlot.cpp`
- Create: `libs/qCC_db/include/ccMeshGLCache.h`, `libs/qCC_db/src/ccMeshGLCache.cpp`
- Modify: `libs/qCC_db/include/CMakeLists.txt`, `libs/qCC_db/src/CMakeLists.txt`, `libs/qCC_db/test/CMakeLists.txt`
- Create: `libs/qCC_db/test/TestMeshGLCache.cpp`

**Interfaces:**
- Consumes: Task 2 stamps, Task 4 and 5 accessors, Task 6 fills and checks, Task 7 harness.
- Produces:

```cpp
//! One cached GL buffer. Generic: it knows nothing about meshes.
class QCC_DB_LIB_API ccGLBufferSlot
{
  public:
	using Stamps = std::array<std::uint64_t, 4>; // unused entries are 0

	//! True when the buffer exists in the current share group, isCreated() is true,
	//! and the stored stamps and entry count equal the arguments.
	bool isFresh(const Stamps& stamps, std::size_t entryCount) const;

	enum class Result { Ok, AllocationFailed, UnmapFailed };
	//! Sizes the buffer with glBufferData, then copies src with glBufferSubData. Leaves the binding at 0.
	Result upload(QOpenGLFunctions_2_1* gl, QOpenGLBuffer::Type type, GLenum usage, const void* src,
	              std::size_t byteCount, std::size_t entryCount, const Stamps& stamps);
	//! Sizes the buffer, maps it write-only, calls fill(mappedPointer), unmaps. Leaves the binding at 0.
	Result rebuild(QOpenGLFunctions_2_1* gl, QOpenGLBuffer::Type type, GLenum usage,
	               std::size_t byteCount, std::size_t entryCount, const Stamps& stamps,
	               const std::function<void(void*)>& fill);
	bool        bind();   // caller resets the binding
	void        release(); // destroys the QOpenGLBuffer; safe with no current context
	std::size_t entryCount() const;
	std::size_t byteCount() const;   // own count; never QOpenGLBuffer::size()
	unsigned    rebuildCount() const; // counts upload() and rebuild() calls that returned Ok
};

struct QCC_DB_LIB_API ccGLBufferTestHooks
{
	static bool failNextAllocation; // next upload/rebuild returns AllocationFailed, then resets
	static bool failNextUnmap;      // next rebuild returns UnmapFailed, then resets
};

enum class ccMeshBufferKind
{
	IdxPosition, IdxRGBA, IdxSFColor, IdxVertexNormal,
	ExpPosition, ExpRGBA, ExpSFColor, ExpVertexNormal, ExpTriNormal, ExpTexCoord,
	TrianglesIndexed, TrianglesExpanded, WireIndexed, WireExpanded,
	Count
};
inline unsigned ccMeshBufferBit(ccMeshBufferKind k) { return 1u << static_cast<unsigned>(k); }

enum class ccMeshCachePrepare { Ready, SourceCheckFailed, RebuildFailed, Marked };

class QCC_DB_LIB_API ccMeshVertexCache
{
  public:
	explicit ccMeshVertexCache(ccMesh& owner);
	//! Clears a failed mark whose stored stamp values differ from the current ones.
	bool               failed();
	ccMeshCachePrepare prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, QString& warning);
	ccGLBufferSlot&    slot(ccMeshBufferKind kind);
	void               releaseAll(); // also clears the failed mark
};

class QCC_DB_LIB_API ccMeshIndexCache
{
  public:
	explicit ccMeshIndexCache(ccGenericMesh& owner);
	bool               failed();
	ccMeshCachePrepare prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, QString& warning);
	ccGLBufferSlot&    slot(ccMeshBufferKind kind);
	//! Recomputed when the triangles stamp (and the sub-mesh stamp) changes.
	bool               maxVertexIndex(unsigned& maxIndex);
	bool               maxGlobalTriangle(unsigned& maxIndex); // sub-mesh only
	void               releaseAll();
};
```

- [ ] **Step 1: Write the failing tests (GL, offscreen)**

```cpp
void TestMeshGLCache::firstPrepareBuildsOnlyTheAskedBuffers()
{
	// prepare(IdxPosition | IdxRGBA) -> Ready
	// QCOMPARE(slot(IdxPosition).rebuildCount(), 1u); QCOMPARE(slot(IdxVertexNormal).rebuildCount(), 0u);
}
void TestMeshGLCache::secondPrepareRebuildsNothing();
void TestMeshGLCache::changeRebuildsOnlyDependents_data()
{
	// cloud.pointsHaveChanged()   -> IdxPosition, ExpPosition
	// cloud.colorsHaveChanged()   -> IdxRGBA, ExpRGBA
	// cloud.normalsHaveChanged()  -> IdxVertexNormal, ExpVertexNormal
	// sf.setMinDisplayed / scale.update() / switch of displayed SF -> IdxSFColor, ExpSFColor
	// mesh.setTriangleNormalIndexes -> ExpTriNormal
	// mesh.setTriangleTexCoordIndexes -> ExpTexCoord
	// mesh.swapTriangles -> every Exp* kind, TrianglesIndexed, WireIndexed, WireExpanded
	// sub.setTriangleIndex -> the sub-mesh's TrianglesIndexed, TrianglesExpanded, Wire*; no vertex cache kind
	// cloud resize of the color table -> IdxRGBA (entry count differs)
}
void TestMeshGLCache::entryCountsAndByteCounts(); // IdxPosition: cloud.size() entries, 12 bytes each; ExpSFColor: 3 * triCount entries, 3 bytes each
void TestMeshGLCache::shortSourceFailsTheCheck_data(); // short RGBA, short normals, short SF -> SourceCheckFailed; failed() stays false
void TestMeshGLCache::shortSourceWarnsOncePerStampValue()
{
	// First prepare: warning is not empty. Second prepare: warning is empty.
	// After cloud.colorsHaveChanged(): warning is not empty again.
}
void TestMeshGLCache::unmapFailureIsRetried()
{
	// ccGLBufferTestHooks::failNextUnmap = true;
	// QCOMPARE(prepare(ExpPosition), ccMeshCachePrepare::RebuildFailed); QVERIFY(!cache.failed());
	// QCOMPARE(prepare(ExpPosition), ccMeshCachePrepare::Ready);
}
void TestMeshGLCache::allocationFailureSetsTheMark()
{
	// failNextAllocation = true; prepare -> RebuildFailed; QVERIFY(cache.failed());
	// Every slot of that cache object is released. warning names the mesh and the reason.
	// Next prepare -> Marked, warning empty.
}
void TestMeshGLCache::markClearsOnStampChangeAndOnRelease();
void TestMeshGLCache::bindingsAreZeroAfterPrepare_data(); // Ready, SourceCheckFailed, RebuildFailed, Marked
void TestMeshGLCache::secondShareGroupRebuilds();         // context not shared: rebuildCount goes 1 -> 2
void TestMeshGLCache::sharedContextReusesBuffers();       // context shared: rebuildCount stays 1
void TestMeshGLCache::deleteWithNoCurrentContext();       // doneCurrent(); delete mesh; no crash
void TestMeshGLCache::deleteAfterContextDestroyed();      // destroy harness; delete mesh; no crash
```

- [ ] **Step 2: Run; expect a compile failure** (`ccMeshGLCache.h` not found).

- [ ] **Step 3: Implement `ccGLBufferSlot`**
  - Sizes use `glBufferData` and `glBufferSubData` with `GLsizeiptr`, on the bound `QOpenGLBuffer`.
  - `glGetError` after the allocation detects `GL_OUT_OF_MEMORY`.
  - The slot stores `QOpenGLContext::currentContext()->shareGroup()` at build time.
  - `glUnmapBuffer` that returns `GL_FALSE` releases the buffer and returns `UnmapFailed`.
  - More than 2147483647 entries returns `AllocationFailed`.

- [ ] **Step 4: Implement the two caches**
  - `prepare` order: read every needed `current()`; run `CheckSources`; rebuild each stale slot; reset bindings.
  - `current()` is read before any read of the source data.
  - Stamp dependencies per kind: spec sections "Vertex cache buffers" and "Index cache buffers".
  - The SF color slot stores the stamp of the scale that `getColorScale()` returns at fill time.
  - Direct upload (`ccGLBufferSlot::upload`): `IdxPosition`, `IdxRGBA`, and `TrianglesIndexed` of a `ccMesh`.
    - One `static_assert` on element size guards each direct upload.
  - Every other kind uses `ccGLBufferSlot::rebuild` with a Task 6 fill in `ccParallel::Mode::Parallel`.
  - Staging memory: the mapped buffer. The cache allocates no CPU staging array.
  - Usage hint: `GL_DYNAMIC_DRAW` for vertex cache kinds; `GL_STATIC_DRAW` for index cache kinds.
  - `WireExpanded` for a `ccMesh`: `FillWire(mesh, Layout::Expanded, …)` into the mesh's index cache.
  - An expanded fill starts only when the largest vertex number is below the cloud size.
  - `SourceCheckFailed` and `UnmapFailed` set no mark. `AllocationFailed` sets the mark of the owning cache object.
  - Mark content: spec section "Buffer life", "Failed marks".
  - The cache has no time-based release. Buffers leave only on the spec's release events.
  - `prepare` logs nothing. It returns the warning text; Task 10 logs it.

- [ ] **Step 5: Run with the GL requirement on**
  - Run: `ctest --preset win-release -R TestMeshGLCache --output-on-failure` with `CC_TEST_REQUIRE_GL=1`
  - Expected: `100% tests passed`, 0 skipped.

- [ ] **Step 6: Commit**
  - Message subject: `feat: add per-mesh GPU buffer caches with stamp-based rebuild`

---

### Task 10: Cached draw for ccMesh and the frame order

**Tier:** Fable.

**Files:**
- Modify: `libs/qCC_db/include/ccGenericMesh.h`, `libs/qCC_db/src/ccGenericMesh.cpp`
- Modify: `libs/qCC_db/include/ccMesh.h`, `libs/qCC_db/src/ccMesh.cpp`
- Create: `libs/qCC_db/test/TestMeshCachedDraw.cpp`

**Interfaces:**
- Consumes: `DisplayFlags`, `evaluateDisplayFlags`, `lodWanted` (Task 8); caches (Task 9); harness and `Mode` (Task 7).
- Produces in `ccGenericMesh` (public):

```cpp
static void SetGLCacheEnabled(bool state); // default false until Task 14
static bool IsGLCacheEnabled();
//! Vertex cache to draw from. Default: nullptr (the mesh uses the per-frame shader path).
virtual ccMeshVertexCache* vertexCacheForDraw();
ccMeshIndexCache&          indexCache();
//! Expanded when (hasTriNormals() && triNormsShown()) || (hasTextures() && materialsShown()).
ccMeshBufferFill::Layout   cacheLayout() const;
```

- Produces in `ccMesh`: `ccMeshVertexCache* vertexCacheForDraw() override;` (returns its own cache).
- `~ccGenericMesh` moves to the `.cpp` file. The caches are `std::unique_ptr` members with forward declarations.

- [ ] **Step 1: Write the failing tests (GL, offscreen)**

```cpp
void TestMeshCachedDraw::cachedImageEqualsPerFrameImage_data(); // one row per Mode of Task 7
void TestMeshCachedDraw::cachedImageEqualsPerFrameImage()
{
	// ccGenericMesh::SetGLCacheEnabled(false); const QImage ref = h.render(mesh);
	// QCOMPARE(mesh.lastDrawPath(), ccGenericMesh::DrawPath::PerFrameShader);
	// ccGenericMesh::SetGLCacheEnabled(true);  const QImage img = h.render(mesh);
	// QCOMPARE(mesh.lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	// QVERIFY(img == ref); // every pixel, every channel
}
void TestMeshCachedDraw::motionFrameEqualsStillFrame();      // CC_LOD_ACTIVATED, minLODTriangleCount = 16
void TestMeshCachedDraw::textureStaysDuringMotion();         // QVERIFY(motionImage == stillImage) on a textured mesh
void TestMeshCachedDraw::wireStaysDuringMotion();
void TestMeshCachedDraw::fallbackMeshStillDrawsPoints();     // path Fallback; motion image differs from still image
void TestMeshCachedDraw::bindingsAreZeroAfterDraw_data();    // cached draw; short color table; injected unmap failure; injected allocation failure
void TestMeshCachedDraw::shortColorTableUsesPerFramePath();  // path PerFrameShader; warning count == 1 after two frames
void TestMeshCachedDraw::shortSFUsesPerFramePath();
void TestMeshCachedDraw::unmapFailureDrawsPerFrameThenRetries(); // frame 1: PerFrameShader; frame 2: Cached
void TestMeshCachedDraw::allocationFailureMarksAndWarnsOnce();   // PerFrameShader on frames 1 and 2; warning count == 1
void TestMeshCachedDraw::failedMeshKeepsLOD();               // marked mesh, motion frame: image differs from still image
void TestMeshCachedDraw::clientPointerDrawWorksAfterCachedDraw()
{
	// Draw mesh A on the cached path. Disable the cache. Draw wired mesh B (per-frame path, :801).
	// QVERIFY(imageOfB == referenceImageOfB);
}
void TestMeshCachedDraw::cloudVBODrawWorksAfterCachedDraw(); // visible vertex cloud, useVBOs = true; image equals its reference
void TestMeshCachedDraw::pickingPassRebuildsNothing();       // rebuildCount of each slot is equal before and after
void TestMeshCachedDraw::layoutToggleBackRebuildsNothing();  // showTriNorms(true) -> draw -> false -> draw -> true -> draw
void TestMeshCachedDraw::switchOffUsesPerFramePath();
```

  - A test `ccLog` instance counts warnings (`ccLog::RegisterInstance`).

- [ ] **Step 2: Run; expect a compile failure** (`SetGLCacheEnabled` is not a member).

- [ ] **Step 3: Implement the frame order in `drawMeOnly`**
  - Follow spec section "Path choice and LOD", steps 1 to 8, in that order.
  - Step 2 candidate test: switch on; `vertexCacheForDraw()` not null; both `failed()` false; evaluation A has no fallback.
  - Step 3: `ccGLSL::BuildDisplayProgram` and `ccGLSL::GetNormalLUTTexture` for the flags of A. No bind.
    - A missing program or LUT texture: evaluation B, then today's path choice.
  - Step 4: build `kindBits` from `cacheLayout()` and the flags of A; call both `prepare` functions.
    - `SourceCheckFailed`, `RebuildFailed` or `Marked`: evaluation B, then the per-frame shader path.
    - Log each non-empty warning once, with `ccLog::Warning`.
  - Step 5: after `Ready` from both, no exit from the cached path exists.
  - Steps 7 and 8 reuse today's state setup, program bind and texture bind with the kept flags.
  - The branch sits before the chunk loop (`:599`). The chunk loop keeps its content.

- [ ] **Step 4: Implement the cached draw (step 8)**
  - Attribute pointers match today's: position 3 × `GL_FLOAT`; normal 1 × `GL_FLOAT`; texture 2 × `GL_FLOAT`.
  - RGBA: 4 × `GL_UNSIGNED_BYTE`, normalized. SF color: 3 × `GL_UNSIGNED_BYTE`, normalized.
  - Normals: the triangle-normal buffer when `showTriNormals` is true, else the vertex-normal buffer.
  - Color override and picking: no color buffer; `glColor` carries the color.
  - Triangles, indexed layout: `glDrawElements(GL_TRIANGLES, …, GL_UNSIGNED_INT, nullptr)`.
  - Triangles, `ccMesh` in expanded layout: `glDrawArrays(GL_TRIANGLES, 0, 3 * size())`.
  - Wire: `glDrawElements(GL_LINES)` with the wire slot of the layout. No `glPolygonMode`.
  - Before the draw call: the largest index is below the entry count of every bound buffer.
  - After the draw: disable the arrays; set both buffer bindings to 0.
  - Record `DrawPath::Cached`.

- [ ] **Step 5: Run with the GL requirement on**
  - Run: `ctest --preset win-release -R "TestMeshCachedDraw|TestMeshDrawPaths" --output-on-failure`
  - Expected: `100% tests passed`, 0 skipped.
  - If an image row fails by a small pixel difference: stop. Report the measured difference. Add no tolerance.

- [ ] **Step 6: Commit**
  - Message subject: `feat: draw cached meshes from per-mesh GPU buffers (switch off)`

---

### Task 11: Sub-mesh cached draw

**Tier:** Fable.

**Files:**
- Modify: `libs/qCC_db/include/ccSubMesh.h`, `libs/qCC_db/src/ccSubMesh.cpp`
- Modify: `libs/qCC_db/src/ccGenericMesh.cpp`
- Create: `libs/qCC_db/test/TestSubMeshCachedDraw.cpp`

**Interfaces:**
- Consumes: Task 10 frame order and draw.
- Produces in `ccSubMesh`: `ccMeshVertexCache* vertexCacheForDraw() override;`
  - It returns `getAssociatedMesh()->vertexCacheForDraw()`, or `nullptr` with no parent.

- [ ] **Step 1: Write the failing tests (GL, offscreen)**

```cpp
void TestSubMeshCachedDraw::imageEqualsPerFrameImage_data(); // indexed layout; expanded layout (tri normals); wire in both
void TestSubMeshCachedDraw::drawsWhenParentWasNeverDrawn();  // path Cached; image equals reference
void TestSubMeshCachedDraw::subMeshShowsSFWhileParentShowsRGB(); // both images equal their references
void TestSubMeshCachedDraw::subMeshHoldsNoVertexBuffer();    // sub.indexCache() slots built; parent vertex cache slots built
void TestSubMeshCachedDraw::expandedSubMeshUsesDrawElements(); // TrianglesExpanded rebuildCount == 1 on the sub-mesh
void TestSubMeshCachedDraw::parentFailureSeenInSubMeshDraw()
{
	// failNextAllocation = true; draw sub-mesh 1 (the vertex buffer rebuild fails).
	// Then draw the parent and sub-mesh 2.
	// QCOMPARE(each.lastDrawPath(), ccGenericMesh::DrawPath::PerFrameShader);
}
void TestSubMeshCachedDraw::indexCacheFailureAffectsOnlyThatSubMesh();
void TestSubMeshCachedDraw::parentShrinkUsesPerFramePath()
{
	// parent.resize(smaller) leaves a global triangle number past the parent size.
	// QCOMPARE(sub.lastDrawPath(), ccGenericMesh::DrawPath::PerFrameShader);
}
void TestSubMeshCachedDraw::multiMaterialSubMeshStaysOnFallback(); // materials shown, parent has two materials
```

- [ ] **Step 2: Run; expect failures** (sub-mesh draws report `PerFrameShader`).

- [ ] **Step 3: Implement**
  - A sub-mesh evaluates `cacheLayout()` with its own display flags.
  - The sub-mesh asks the parent's vertex cache for the kinds its own flags need.
  - Indexed layout: `TrianglesIndexed` from `FillSubMeshTriangles(…, Layout::Indexed, …)`.
  - Expanded layout: `TrianglesExpanded` from `FillSubMeshTriangles(…, Layout::Expanded, …)`; draw with `glDrawElements`.
  - Sub-mesh index slots depend on the parent's triangles stamp and the sub-mesh stamp.
  - The range check for the expanded layout uses `3 * maxGlobalTriangle + 2`.

- [ ] **Step 4: Run** `ctest --preset win-release -R "TestSubMeshCachedDraw|TestMeshCachedDraw"`. Expected: `100% tests passed`, 0 skipped.

- [ ] **Step 5: Commit**
  - Message subject: `feat: draw sub-meshes from the parent mesh's GPU buffers`

---

### Task 12: Buffer life

**Tier:** Fable.

**Files:**
- Modify: `libs/qCC_db/include/ccGenericMesh.h`, `libs/qCC_db/src/ccGenericMesh.cpp`
- Modify: `libs/qCC_db/include/ccMesh.h`, `libs/qCC_db/src/ccMesh.cpp`
- Create: `libs/qCC_db/test/TestMeshBufferLife.cpp`

**Interfaces:**
- Produces in `ccGenericMesh`:
  - `void setDisplay(ccGenericGLDisplay* win) override;`
  - `void removeFromDisplay(const ccGenericGLDisplay* win) override;`
  - `virtual void releaseGLCache();` — releases the index cache. `ccMesh` override also releases its vertex cache.

- [ ] **Step 1: Write the failing tests (GL, offscreen)**

```cpp
void TestMeshBufferLife::setDisplayReleasesAndNextDrawRebuilds()
{
	// Draw (rebuildCount == 1). mesh.setDisplay(&otherDisplay): entryCount of each slot == 0.
	// mesh.setDisplay(nullptr); draw: rebuildCount == 2; path Cached.
}
void TestMeshBufferLife::removeFromDisplayReleases();
void TestMeshBufferLife::subMeshReleaseKeepsParentVertexBuffers();
void TestMeshBufferLife::subMeshDrawsFromParentOnAnotherDisplay(); // parent released; sub-mesh draw rebuilds; path Cached
void TestMeshBufferLife::releaseClearsFailedMark();
void TestMeshBufferLife::drawInSecondShareGroupRebuilds();  // two harnesses, not shared
void TestMeshBufferLife::secondViewInOneShareGroupRebuildsNothing(); // two harnesses, shared
void TestMeshBufferLife::deleteDrawnMeshWithNoCurrentContext();
void TestMeshBufferLife::deleteDrawnMeshAfterContextDestroyed();
void TestMeshBufferLife::quitReleaseKeepsPerMeshCaches();   // ReleaseOpenGLRessources(); next draw rebuilds nothing
```

  - `otherDisplay` is a test stub of `ccGenericGLDisplay`. Each pure virtual returns a default value.

- [ ] **Step 2: Run; expect failures** (`setDisplay` releases nothing).

- [ ] **Step 3: Implement**
  - `setDisplay`: release when the mesh has a display and the new one differs. Follow `ccPointCloud.cpp:701`.
  - `removeFromDisplay`: release when `win` is the current display. Follow `ccPointCloud.cpp:6324`.
  - `ccSubMesh` releases only its index cache.
  - `ReleaseOpenGLRessources` (`:213`) keeps its content.

- [ ] **Step 4: Run** `ctest --preset win-release -R TestMeshBufferLife`. Expected: `100% tests passed`, 0 skipped.

- [ ] **Step 5: Commit**
  - Message subject: `feat: release mesh GPU buffers on display change`

---

### Task 13: Change-to-picture matrix through the draw

**Tier:** Opus for the tests. Fable for a verdict on each failure.

**Files:**
- Create: `libs/qCC_db/test/TestMeshCacheFreshness.cpp`

**Interfaces:**
- Consumes: everything above. Produces no new interface.

- [ ] **Step 1: Write the tests (GL, offscreen)**
  - Row shape: draw; apply the change; draw cached; draw per-frame; the two images are equal and differ from the first.
  - Each row also checks which slots rebuilt.

```cpp
void TestMeshCacheFreshness::changeShowsOnNextFrame_data()
{
	// One row per touch site of Tasks 4 and 5, with the slots that must rebuild.
	// Extra rows:
	// "vertex move, indexed layout"      -> IdxPosition only
	// "applyGLTransformation_recursive"  -> positions, vertex normals, tri normals; no index slot
	// "getOwnBB after a vertex move"     -> no further rebuild
	// "SF display range"                 -> SF color slot only
	// "color scale replaced"             -> SF color slot only
	// "relative color scale edited in place, then update()" -> SF color slot only
	// "displayed SF switched"            -> SF color slot only
	// "setAssociatedCloud(other cloud)"  -> every vertex cache slot in use
	// "primitive setDrawingPrecision"    -> every slot in use (ccSphere)
	// "notifyMeshDataChanged after an in-place triangle write" -> triangle-dependent slots
}
void TestMeshCacheFreshness::twoMeshesOnOneCloudBothRebuild();
void TestMeshCacheFreshness::hiddenMeshIsNotRebuilt(); // setVisible(false); change; draw: rebuildCount unchanged
```

- [ ] **Step 2: Run**
  - Run: `ctest --preset win-release -R TestMeshCacheFreshness --output-on-failure` with `CC_TEST_REQUIRE_GL=1`
  - Expected: `100% tests passed`, 0 skipped.

- [ ] **Step 3: Handle a failing row**
  - A stale picture means a missing touch call. Add the touch at the writer, in its own commit.
  - A wrong rebuild set means a wrong stamp dependency in Task 9. Fix it in its own commit.
  - Each fix commit names the failing row in its message.

- [ ] **Step 4: Commit**
  - Message subject: `test: prove each source change reaches the next cached frame`

---

### Task 14: Timing, tooltip, and the switch

**Tier:** Sonnet for builds and runs. Fable for the timing verdict.

**Files:**
- Create: `libs/qCC_db/test/BenchMeshDraw.cpp` (program; not registered with `add_test`)
- Modify: `libs/qCC_db/test/CMakeLists.txt`
- Create: `libs/CCAppCommon/test/CheckDecimateTooltip.cmake`
- Modify: `libs/CCAppCommon/CMakeLists.txt`, `libs/CCAppCommon/ui/displaySettingsDlg.ui:717-723`
- Modify: `libs/qCC_db/src/ccGenericMesh.cpp` (switch default), `libs/qCC_db/test/TestMeshCachedDraw.cpp`

**Interfaces:**
- `BenchMeshDraw <triangleCount> <frames>` prints two lines:
  - `static cached_ms=<median> perframe_ms=<median>`
  - `dynamic cached_ms=<median> perframe_ms=<median>`
  - Each value is the CPU time of one `draw()` call, with no `glFinish`.
  - `dynamic` moves one vertex and calls `pointsHaveChanged()` before each frame.

- [ ] **Step 1: Write `BenchMeshDraw` and build it** (release build).

- [ ] **Step 2: Run the timings (Sonnet)**
  - The machine is idle. Runs are serial.
  - Mesh sizes: 10,000, 1,000,000 and 10,000,000 triangles (owner, 2026-11-25). Frame count: the implementer's call, stated in the report.
  - Record each output line in the task report.

- [ ] **Step 3: Timing verdict (Fable)**
  - Goal 1: `static cached_ms` shows no per-vertex work.
  - Anti-goal 3: `dynamic cached_ms` is not higher than `dynamic perframe_ms`.
  - Pass margin (owner, 2026-11-25): `dynamic cached_ms` <= `dynamic perframe_ms`, no margin. `static cached_ms` is expected to be much lower than `static perframe_ms`. A fail stops the plan here; the switch stays off.

- [ ] **Step 4: Commit the benchmark**
  - Message subject: `test: add a draw-time benchmark for the mesh cache`

- [ ] **Step 5: Write the failing tooltip check**
  - `CheckDecimateTooltip.cmake` reads the `.ui` file and fails unless all three properties hold the text below.
  - Register it under `BUILD_TESTING`: `add_test( NAME CheckDecimateTooltip COMMAND ${CMAKE_COMMAND} -P … )`.
  - Text: `Automatically decimate big meshes when moved. Applies only to meshes that cannot use the GPU cache.`
  - Run: `ctest --preset win-release -R CheckDecimateTooltip`. Expected: FAIL.

- [ ] **Step 6: Change the `.ui` file**
  - Add a `toolTip` property to `decimateMeshBox`. Set `statusTip` and `whatsThis` to the same text.
  - Run the check again. Expected: PASS.
  - Commit. Message subject: `ui: say that mesh decimation applies only without the GPU cache`

- [ ] **Step 7: Write the failing switch test**

```cpp
void TestMeshCachedDraw::cacheIsOnByDefault()
{
	// First test function of the file; it runs before any SetGLCacheEnabled call.
	QVERIFY(ccGenericMesh::IsGLCacheEnabled());
}
```

  - Run. Expected: FAIL.

- [ ] **Step 8: Set the switch default to `true`**
  - Run: `ctest --preset win-release --output-on-failure` with `CC_TEST_REQUIRE_GL=1` (whole suite).
  - Expected: `100% tests passed`, and the output reports 0 skipped tests.

- [ ] **Step 9: Build the application and run the manual check (Sonnet)**
  - Run: `cmake --build --preset win-release` (all targets).
  - Start CloudCompare. Show a label marker, a clip box and a polyline arrow. Quit.
  - Expected: exit with no crash.
  - This step cannot run headless. Report it as not run when no desktop session exists.

- [ ] **Step 10: Commit the switch**
  - Message subject: `perf: turn the mesh GPU buffer cache on by default`

---

### Task 15: Refresh GPU cache command (owner, 2026-11-26)

**Tier:** Opus.

**Files:**
- Modify: `qCC/ui_templates/mainWindow.ui` (Display menu, `menuDisplay` at `:61`), `qCC/mainwindow.h`, `qCC/mainwindow.cpp`
- Modify or create in `libs/qCC_db`: one generic helper that releases the GL caches of every mesh under a `ccHObject` tree (the builder picks the most sharable place)
- Create: a qCC_db test for the helper; modify `libs/qCC_db/test/CMakeLists.txt`

**Interfaces:**
- Consumes: `virtual ccGenericMesh::releaseGLCache()` (Task 12).
- Produces: the helper, and the action `Refresh GPU cache` in the Display menu.

- [ ] **Step 1: Write the failing helper test (GL)**
  - A tree with a mesh, a sub-mesh and a nested mesh, each drawn once on the cached path.
  - After the helper: every cache slot of each mesh has entry count 0; the next draw rebuilds each needed slot once; the picture equals the per-frame picture.
  - A tree with no mesh: no effect, no crash.
- [ ] **Step 2: Implement the helper.** No GL call outside a current context; release only through `releaseGLCache()`.
- [ ] **Step 3: Add the menu item.** Text `Refresh GPU cache`; status tip `Rebuild the GPU buffers of all meshes. Use it if a mesh shows an out-of-date picture.` On trigger: call the helper on the DB root, then redraw all views.
- [ ] **Step 4: Build the app (`win-release-app` preset) and run all tests.**
- [ ] **Step 5: Commit.** Subject: `feat: add a Display menu command that refreshes the mesh GPU cache`

---

## Self-review record

- Spec coverage: each spec section maps to a task.
  - Change detection, stamps: Tasks 2, 4, 5. Rebuild, thread safety: Tasks 3, 6, 9.
  - Source checks: Tasks 6, 9, 10. Path choice and LOD: Tasks 8, 10. Draw: Tasks 10, 11.
  - Buffer life, failed marks: Tasks 9, 12. LOD control tooltip: Task 14. Tests: every task. Timing: Task 14.
- Not covered by an automated test:
  - A thread-sanitizer run of the stress test. No such build exists on Windows (spec, "Tests").
  - The manual exit check (Task 14, Step 9).
- Writers found by search that the spec's lists do not name:
  - `ccGenericPrimitive.cpp:285`, `:290`, `:321`; `ccCoordinateSystem.cpp:149`, `:155`.
  - Primitive `buildUp` bodies (`m_triNormals->addElement`).
  - `ccMesh::subdivide` and `ccMesh::mergeDuplicatedVertices` (in-place triangle writes).
- Not swept: in-place writers outside `libs/qCC_db` (application, plugins). The spec names this gap.

## Glossary

- **Change stamp**: the value a cache slot stores per source; a different current value makes the slot stale.
- **Sequence**: the one process-wide counter; it makes stamp values unique across DLLs.
- **Touch**: the writer's notice to a stamp; tests assert it at each writer.
- **Slot**: one cached GL buffer with its stamps, entry count, byte count and share group.
- **Kind**: the name of one slot of a cache; `kindBits` names the slots a draw needs.
- **Indexed layout / expanded layout**: one entry per vertex, or three entries per triangle; `cacheLayout()` chooses.
- **Vertex cache / index cache**: the two slot owners; a sub-mesh owns only an index cache.
- **Evaluation A / evaluation B**: `evaluateDisplayFlags` with LOD off, and with `lodWanted`; the frame order picks one.
- **Candidate**: a mesh that passed step 2 of the frame order; only a candidate reaches `prepare`.
- **Failed mark**: the state of a cache object after an allocation failure; `failed()` reads and clears it.
- **Per-frame shader path**: the chunk loop; the reference picture in each image test.
- **Fallback path**: the `glBegin` path; unchanged, named to keep it apart from the per-frame shader path.
- **Direct upload**: a slot filled from the source array with no CPU fill; `ccGLBufferSlot::upload`.
- **Staging memory**: where a fill writes; here the mapped GL buffer.
- **Block**: the unit of `ccParallel::ForBlocks`; each worker writes one block's range.
- **Share group**: the set of GL contexts that see one buffer; a slot from another group is rebuilt.
- **Harness**: the offscreen context, FBO and draw context that the GL tests share.
- **Switch**: `ccGenericMesh::SetGLCacheEnabled`; it keeps the cached path unreachable until Task 14.
- **Test hook**: a static flag that makes the next allocation or unmap fail; it drives the failure tests.
- **C1**: the ruling that the evaluation resolves the color override flags.
