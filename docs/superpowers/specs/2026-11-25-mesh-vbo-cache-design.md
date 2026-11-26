# Mesh GPU buffer cache — design

## Intent
- Owner symptom: "slow frame rate on even small meshes".
- Owner diagnosis: "the cpu prepares and sends to the gpu single threaded".
- Confirmed: the GPU renders (log: `Renderer: NVIDIA GeForce RTX 4090/PCIe/SSE2`, `GL version: 4.6.0`, `VBOs available`, `Shaders available`).
- Model: Blender's per-object GPU batch cache (reference only; no code is copied or ported).

## Today
- All line numbers in this file refer to `libs/qCC_db/src/ccGenericMesh.cpp` unless a file is named.
- `ccGenericMesh::drawMeOnly` (`:237`) runs every frame.
- State setup and path choice (`:237`–`:597`):
  - It reads the display flags, sets light, material, default color, blend, stipple.
  - It chooses the fallback path with `fallBackDisplay` (`:481`).
  - It builds the GLSL program (`:507`) and binds the texture and the normal LUT texture.
- Per-frame shader path (chunk loop `:599`–`:820`):
  - Per chunk of `ccChunk::SIZE` (65536) triangles, the CPU writes 3 vertices per triangle into `static` arrays (`:127`–`:149`).
  - It writes the matching RGBA colors, SF colors, normal indexes and texture coordinates.
  - It uploads into shared `static` VBOs (`:208`–`:211`) and calls `glDrawArrays` (`:797`).
  - Wireframe: `glDrawElements(GL_LINES)` with a client-side index array (`:801`, `:151`).
  - LOD: `GL_POINTS` at the vertices of every `decimStep`-th triangle of each chunk (`:609`, `:797`).
  - LOD is active only above `minLODTriangleCount` triangles (`:276`; default 2500000, `ccGLDrawContext.h:187`).
- Fallback path (`:835`–`:1053`): `glBegin`/`glEnd` per triangle (`:870`).
- Fallback reasons (`:481`–`:486`):
  - hidden vertices (`visibilityFiltering`);
  - materials or textures with more than one material;
  - SF with hidden values;
  - normal LUT texture failure, static VBO failure, or no shader.
- A sub-mesh takes `hasUniqueMaterial` from its parent (`ccSubMesh.cpp:365`). Sub-meshes of a multi-material mesh use the fallback path when materials show.
- Point clouds cache VBOs per chunk with update flags (`ccPointCloud::vboSet`, `ccPointCloud.h:1009`; `ccPointCloud::updateVBOs`, `ccPointCloud.cpp:6026`).
- The mesh path needs no change notice today: it reads all source data again each frame.

## Goals
1. On a frame where nothing changed, a mesh on the shader path does no per-vertex or per-triangle CPU work.
2. The mesh keeps its own GPU buffers between frames.
3. Vertex-shared meshes draw through an index buffer (`glDrawElements`).
4. Only the buffers whose source data changed are rebuilt.
5. The rebuild of a buffer runs on many CPU threads.
6. The upload runs once per rebuild, on the GL thread.
7. Sub-meshes hold only index buffers and draw from the parent mesh's vertex buffers.
8. The picture stays the same as today, in every display mode. LOD on camera motion is the one exception (see Draw).

## Non-goals
- No change to the point-cloud draw path.
- No change to the `glBegin` fallback path. Each fallback reason gets its own follow-up ticket.
- No move to a newer graphics API.
- No separate render thread.
- No new external dependency.

## Anti-goals
- A frame that shows stale data after a change (wrong colors, old geometry, old SF range).
- A data race between GL-thread drawing and worker-thread filling.
- Higher frame time for a mesh that changes every frame (for example during an edit) than today.

## Constraints
- All GL calls stay on the thread of the current GL context.
- OpenGL functions in use: `QOpenGLFunctions_2_1`, compatibility profile, GLSL `#version 120` (`ccGLSLHelper.cpp:83`).
- Contexts are shared (`Qt::AA_ShareOpenGLContexts`, `libs/CCAppCommon/src/ccApplicationBase.cpp:90`). VBOs are shared across 3D views. VAOs are not shared: do not use VAOs.
- Threads: OpenMP, already used in `qCC_db` (`:1477`). No new dependency.
  - Apple builds have no OpenMP (`cmake/CMakeExternalLibs.cmake:46`). The fill is serial there.
  - The existing pragma is off in debug builds (`:1476`). The fill is serial there too.
- Platform (owner, 2026-11-25: "Let's start with Windows for now"):
  - Windows release builds are the target. The multithreaded rebuild must hold there.
  - Tests and timings run on Windows.
  - Other platforms and debug builds keep the serial fill. The code must still compile there.
  - Goal 5 holds only where OpenMP is on.
- Generic code (change stamp, parallel block loop) goes in the most shared home that `qCC_db` allows, not inside `ccGenericMesh`.
- `PointCoordinateType` is `float` (`libs/qCC_db/extern/CCCoreLib/include/CCTypes.h:9`). No build option changes it.
- CCCoreLib facts in this file are checked against `libs/qCC_db/extern/CCCoreLib`.

## Approaches
1. Parallel fill every frame.
   - Smallest change.
   - Work still repeats every frame.
   - Rejected: does not meet goal 1.
2. Pipelined fill (workers fill chunk k+1 while GL draws chunk k).
   - Hides more CPU time.
   - Work still repeats every frame; more sync.
   - Rejected: does not meet goal 1.
3. Per-mesh cached buffers, parallel rebuild on change. **Chosen.**
   - Most frames do no CPU preparation.
   - Same pattern as point clouds.

### Vertex buffer location (sub-decision of approach 3)
1. Mesh owns its vertex buffers. **Chosen (owner, 2026-11-25), with sub-meshes using the parent's buffers.**
   - Cloud code path for drawing stays unchanged.
   - Mesh controls buffer life.
   - Second GPU copy of the vertices exists only when the vertex cloud is also drawn with VBOs.
2. Mesh uses the cloud's VBOs.
   - One GPU copy.
   - Rejected: cloud VBOs are chunked, so one index buffer cannot address them.

## Decisions
- 2026-11-25, owner: approach 3.
- 2026-11-25, owner: index buffers.
- 2026-11-25, owner: vertex buffer option 1, with sub-meshes drawing from the parent mesh's vertex buffers.
- 2026-11-25, owner: no safety net for edits that send no notice, as a first try (see "Edits that send no notice").
- 2026-11-25, owner: no LOD on the cached path, like Blender (see Draw).
- 2026-11-25, owner: keep the LOD control, with a tooltip that says it applies only to meshes that cannot use the cache.
- 2026-11-25, owner: start with Windows (see Constraints).
- 2026-11-25, owner: the evaluation also resolves the color override flags (`:429`–`:433`). State setup still sets `defaultColor = m_tempColor`.
- 2026-11-26, owner: add a "Refresh GPU cache" item to the Display menu as a workaround for a stale picture. It frees the cached buffers of every mesh in the scene; the next frame rebuilds them (owner: "Would it be possible to add a control to expire the cache and refresh it as a work around"; placement: Display menu item).
- Every other decision below is marked "(designer's call)".

### Scope of the code change
- The change adds a branch before the chunk loop (`:599`–`:820`). The chunk loop stays in the code.
- A mesh on the cached path takes the branch and skips the chunk loop.
- The chunk loop stays the per-frame shader path. It is the path after a cache failure and the reference for tests.
- The display-flag computation (`:276`–`:369`) and `fallBackDisplay` (`:481`) change order only (see "Path choice and LOD").
- The color override flags (`:429`–`:433`) move into the evaluation, so the program lookup (`:497`) reads the final `showColors`.
- GL state setup (`:371`–`:473`), program bind and texture bind (`:558`–`:597`, `:822`–`:833`) keep their content.
- One static switch turns the cached path off (default: on). Tests and timing use it. (designer's call)

### Path choice and LOD
- Problem today: `lodEnabled` (`:276`) is set before the path choice and changes three things.
  - `showWired = !lodEnabled && ...` (`:280`).
  - `showTextures = ... && !lodEnabled` (`:355`).
  - No texture flag in the program (`:501`).
- Without a change, a cached mesh above `minLODTriangleCount` loses texture and wireframe during camera motion.
- Rule: a mesh that draws on the cached path has `lodEnabled == false` and `decimStep == 1` for the whole frame. (designer's call)
- The flag computation (`:276`–`:369`) and the `fallBackDisplay` test (`:481`) become one evaluation with `lodEnabled` as input. (designer's call)
- Frame order: (designer's call)
  1. Evaluation A: `lodEnabled = false`.
  2. Candidate test: the switch is on, a vertex cache exists, both failed marks are clear, evaluation A gives no fallback.
  3. Candidate only: get the program and the normal LUT texture for the flags of A (`:507`, `:514`). Do not bind them.
  4. Candidate only: run the source checks, then rebuild each stale needed buffer. Reset the buffer bindings.
  5. Steps 3 and 4 passed: the mesh is on the cached path. It keeps the flags of A.
  6. Every other mesh: evaluation B with today's `lodEnabled` (`:276`). It keeps the flags of B.
  7. GL state setup (`:371`–`:473`) with the kept flags.
  8. Program and texture bind (`:558`–`:597`), then the draw.
- No exit from the cached path exists after step 5.
  - Reason: the state setup, the program attributes (`:501`–`:505`) and the material and texture bind (`:575`–`:585`) depend on the flags.
  - A change of flags after `glPushAttrib` (`:371`) or `prog->bind()` (`:568`) leaves wrong GL state.
- Where a mesh goes when a step fails:
  - No program or no LUT texture in step 3: evaluation B, then today's path choice.
    - Today a missing program or LUT texture leads to the `glBegin` path (`:519`, `:558`, `:835`), not to the per-frame shader path.
  - A failed source check or a failed rebuild in step 4: evaluation B, then the per-frame shader path.
  - Evaluation B gives fallback: the `glBegin` path.
- Steps 1 to 6 change no GL state other than buffer bindings, which step 4 resets.
- The evaluation has no side effect. `registerEntity` (`:331`) runs once per frame, outside it.
- Result: the `glBegin` path and the per-frame shader path keep today's LOD, wireframe rule and texture rule.

### Cache objects
- Vertex cache: one per `ccMesh`. It holds vertex attribute buffers.
- Index cache: one per `ccGenericMesh` (so one per `ccMesh` and one per `ccSubMesh`). It holds index buffers.
- One virtual method on `ccGenericMesh` returns the vertex cache to draw from. (designer's call)
  - `ccMesh` returns its own.
  - `ccSubMesh` returns the vertex cache of `getAssociatedMesh()` (`ccSubMesh.h:162`).
  - The default returns none. A mesh class with no vertex cache uses the per-frame shader path.
- Each buffer is built lazily: only when a draw needs it. (designer's call)
- Each buffer is a `QOpenGLBuffer`, as in `ccPointCloud::VBO` (`ccPointCloud.cpp:81`). (designer's call)

### Layout choice
- Expanded layout when `(hasTriNormals() && triNormsShown()) || (hasTextures() && materialsShown())`. Indexed layout otherwise. (designer's call)
- The layout does not depend on entity picking, light state or LOD. This prevents a rebuild on each pick or camera move.
- A sub-mesh evaluates the rule with its own display flags.
- A parent's vertex cache can hold buffers of both layouts at the same time.

### Vertex cache buffers
- Indexed set: one entry per vertex of the associated cloud, in cloud order.
- Expanded set: 3 entries per triangle of the parent `ccMesh`. Triangle `t` owns entries `3t`, `3t+1`, `3t+2`.
- Each attribute kind has its own buffer. A sub-mesh can show SF while the parent shows RGB. (designer's call)

- Position: 3 × `PointCoordinateType` per entry.
  - Source: cloud points. Depends on: cloud points stamp.
- RGBA color: 4 × `GL_UNSIGNED_BYTE` per entry.
  - Source: `ccPointCloud::rgbaColors()`. Depends on: cloud colors stamp.
- SF color: 3 × `GL_UNSIGNED_BYTE` per entry.
  - Source: `ccScalarField::getValueColor`. Depends on: SF stamp and color scale stamp.
- Vertex normal index: 1 × `GL_FLOAT` per entry.
  - Source: `ccPointCloud::normals()`. Depends on: cloud normals stamp.
- Triangle normal index (expanded set only): 1 × `GL_FLOAT` per entry.
  - Source: `getTriangleCompressedNormals`. Depends on: mesh triangle-normals stamp.
- Texture coordinate (expanded set only): 2 × `GL_FLOAT` per entry.
  - Source: `getTriangleTexCoordinates`. Depends on: mesh texture-coordinates stamp.
- Every buffer of the expanded set also depends on the mesh triangles stamp.
- Positions are `float`. The attribute type is `GL_FLOAT`.
  - The `GL_DOUBLE` branch at `:746` is dead code. The cached path does not copy it.
  - A `static_assert(sizeof(PointCoordinateType) == sizeof(float))` guards the position buffer. (designer's call)
- A normal index is the compressed normal cast to `float`, as today (`:715`, `:730`).
- A negative triangle-normal index gives normal code 0 (`ccMesh.cpp:2199`). An index past the table end does the same. (designer's call)
- A missing texture coordinate gives `(0, 0)` (`:650`). An index past the table end does the same. (designer's call)
- A null SF color gives `ccColor::lightGreyRGB`, as the cloud does (`ccPointCloud.cpp:6181`). (designer's call)
- The SF color attribute keeps 3 components, so alpha is 1 as today (`:779`).

### Index cache buffers
- All index buffers use `GL_UNSIGNED_INT`.

- Triangles, indexed layout: 3 cloud vertex numbers per triangle.
  - Used by `ccMesh` and `ccSubMesh`.
  - Depends on: mesh triangles stamp; for a sub-mesh, also the sub-mesh stamp.
- Triangles, expanded layout: `3g`, `3g+1`, `3g+2` per local triangle.
  - Used by `ccSubMesh` only. Depends on: sub-mesh stamp.
- Wire: 6 entries per triangle, for edges 1-2, 2-3, 3-1.
  - One per layout in use. Depends on: the same stamps as the triangles of that layout.
- `g` is the global triangle number: `ccSubMesh::getTriGlobalIndex(local)` (`ccSubMesh.h:111`).
- A sub-mesh fill reads the parent's triangles through a `const ccMesh*`: `parent->getTriangleVertIndexes(g)`, const overload (`ccMesh.cpp:1612`).
  - It does not call `ccSubMesh::getTriangleVertIndexes` (`ccSubMesh.cpp:184`). That method is non-const and has no const overload (`ccSubMesh.h:103`).
- A `ccMesh` in the expanded layout draws triangles with `glDrawArrays`. It needs no triangle index buffer.
- A sub-mesh in the expanded layout draws with `glDrawElements` into the parent's expanded set. This keeps goal 7 in both layouts. (designer's call)

### Source size and index range checks
- Reason: `ScalarField::getValue` has no bounds check (`ScalarField.h:171`). Today's path only asserts (`:672`, `:689`, `:727`).
- Reason: per-point arrays of the wrong size occur (commit `6147c051`).
- Before each fill or direct upload, the GL thread checks the source size: (designer's call)
  - RGBA table, normals table and SF hold at least `cloud->size()` entries;
  - `m_triNormalIndexes` and `m_texCoordIndexes` hold at least `size()` entries;
  - each global triangle number of a sub-mesh is below the parent's `size()`.
- The fill length is the cloud size (indexed set) or the triangle count (expanded set). It is never a source's own size.
- The mesh stores its largest vertex number. It is computed with the triangles stamp, also for a `ccMesh` in the expanded layout. (designer's call)
  - An expanded fill starts only when that number is below the cloud size.
  - Each frame, the draw compares the largest index with the entry count of every bound buffer.
- A failed check fails step 4 of the frame order: the mesh uses the per-frame shader path for that frame.
  - It logs one warning per mesh until a stamp of the short source changes.
  - It does not set the failed mark. The checks are O(1) on later frames.
- The per-frame path keeps today's behavior for such data. Its repair is a follow-up ticket.

### Change detection
- A change stamp marks each source. (designer's call)
  - Each stamp value comes from one process-wide 64-bit sequence.
  - Two different sources never hold equal values. A replaced cloud, SF, color scale or table always reads as changed.
  - A new source object takes a new value at construction. A copy-constructed object also takes a new value.
  - `touch()` only sets a dirty flag.
  - `current()` converts a set dirty flag into the next sequence value.
  - Reason: `ccPointCloud::setPointColor` calls the notice once per point (`ccPointCloud.cpp:1804`). A shared atomic increment there is slow.
- Stamps are thread safe. Worker threads call `setPointColor` while the GUI repaints (`ccPointCloud.cpp:2161`, `:2263`, `:2340`).
  - The dirty flag is `std::atomic<bool>`.
  - `touch()` is `store(true, std::memory_order_release)`. The writer calls it after the data write.
  - `touch()` always stores. A "test, then set" form is forbidden: it can drop a notice.
  - `current()` calls `exchange(false, std::memory_order_acq_rel)`. It does this before any read of the source data.
  - The stored stamp value is `std::atomic<std::uint64_t>`.
- Single reader: only the GUI thread (the GL thread) calls `current()`.
  - `current()` asserts this in debug builds when a `QCoreApplication` exists. (designer's call)
  - Any thread can call `touch()`.
- One sequence for the whole process: (designer's call)
  - Inline code in `ccPointCloud.h` (`:167`–`:181`) is compiled into each plugin DLL.
  - A counter in a header gives each DLL its own copy under MSVC. Values then repeat.
  - The counter lives in one `.cpp` file of `qCC_db`. One exported function (`QCC_DB_LIB_API`) returns the next value.
  - `touch()` can stay inline. It only writes the flag of its own object.
- Copy and assignment of the stamp type are defined by hand. `std::atomic` members remove the default ones.
  - Copy construction and move construction: the new object takes a new value.
  - Copy assignment and move assignment: the target takes a new value. Its content changed.
  - The owner classes (`ccScalarField`, `ccColorScale`, `ccPointCloud`, `ccMesh`, `ccSubMesh`) stay copyable where they are today.
- Limit, early notice: a writer touches, the draw reads, the writer then writes more with no new touch.
  - The buffer stays stale until the next touch.
  - `setPointColor` touches on each write, so it has no such limit.
  - A writer with one notice must send it after its last write.
- The cache stores, per buffer: the stamp values, the entry count, and the GL share group it was built in.
- A buffer is stale when any stored value differs from the current one.
- The draw calls `current()` before the fill and stores those values. A touch during the fill causes one more rebuild.
- Why stamps, not the existing flags: the cloud clears them when it updates its own VBOs (SF flag `ccPointCloud.cpp:6206`, update flags `:6282`). A second reader misses the change.
- Today's readers of `ccScalarField::getModificationFlag` and `ccPointCloud::vboSet::updateFlags` stay as they are.

### Stamps and where they are touched
- `ccPointCloud` holds three stamps: points, colors, normals.
  - `pointsHaveChanged` (`ccPointCloud.h:178`) touches points.
  - `colorsHaveChanged` (`ccPointCloud.h:167`) touches colors.
  - `normalsHaveChanged` (`ccPointCloud.h:172`) touches normals.
  - `notifyGeometryUpdate` (`ccPointCloud.cpp:693`) touches points only. (designer's call)
    - It runs for each move of the vertices: `translate` (`:2582`), `scale` (`:2750`), rigid transformation (`:2568`), `invalidateBoundingBox` (`:1846`).
    - Those methods call `normalsHaveChanged` themselves when normals change (`:2537`, `:2647`).
    - A size change of the color or normal table reads as stale through the entry count.
  - Five `releaseVBOs()` call sites follow a data change. Each site gets its own touch of all three stamps.
    - Sites: `append` (`ccPointCloud.cpp:1277`), `unallocateNorms` (`:1289`), `unallocateColors` (`:1302`), `swapPoints` (`:2792`), `addScalarField` (`:5736`).
    - The touch is at the call site. It is not inside `releaseVBOs`.
    - Reason: `releaseVBOs` returns early when the state is `NEW` (`:6292`–`:6295`). That is the normal state of a hidden vertex cloud.
    - Reason: display and LOD callers also call `releaseVBOs`.
  - The `releaseVBOs()` calls for display or LOD reasons get no touch: `ccPointCloud.cpp:706`, `:3561`, `:6328`.
- `ccScalarField` holds one stamp.
  - Every statement that sets `m_modified = true` in `ccScalarField.cpp` also touches the stamp. Use one private method for both. (designer's call)
  - This covers color scale, display range, saturation range, log scale, symmetrical scale, ramp steps, grey NaN, and `computeMinAndMax`.
  - A value write alone (`setValue`) touches nothing. The code base calls `computeMinAndMax` after value writes. The cloud path has the same limit.
  - The copy constructor (`ccScalarField.cpp:50`) takes a new stamp value.
  - The displayed SF is read each frame (`:301`). A switch to another SF reads as a change because stamps are unique.
- `ccColorScale` holds one stamp. (designer's call)
  - Problem: an edit of a relative scale in place sends no SF notice.
    - The editor sets the scale again only when the relative state changes (`libs/CCPluginAPI/src/ccColorScaleEditorDlg.cpp:659`).
    - The properties panel calls `setColorScale` with the same scale (`qCC/db_tree/ccPropertiesTreeDelegate.cpp:2566`).
    - `setColorScale` returns early for an equal pointer (`ccScalarField.cpp:118`).
  - `ccColorScale::update()` (`ccColorScale.cpp:134`) touches the stamp.
  - `insert` (`:83`), `clear` (`:101`), `remove` (`:114`), `setAbsolute` (`:373`) and `setRelative` (`ccColorScale.h:172`) touch it.
  - The SF color buffer stores the stamp of the scale that `getColorScale()` returns at fill time.
- `ccMesh` holds three stamps: triangles, triangle normals, texture coordinates.
  - Rule: every `ccMesh` method that writes `m_triVertIndexes` touches the triangles stamp.
  - Known writers: `addTriangle` (`ccMesh.cpp:1527`), `resize` (`:1552`), `swapTriangles` (`:1588`), `shiftTriangleIndexes` (`:2102`), `flipTriangles` (`:2112`), `merge` (`:1127`), `createNewMeshFromSelection` (`:1627`), `fromFile_MeOnly` (`:2575`).
  - `setAssociatedCloud` (`ccMesh.cpp:109`–`:126`) does not write `m_triVertIndexes`. It needs no touch.
    - The new cloud has other stamp values, so every buffer that reads the cloud is stale.
    - The index range check compares the largest index with the new cloud size.
  - Rule: every method that writes `m_triNormals` or `m_triNormalIndexes` touches the triangle-normals stamp.
  - Known writers, each gets one touch call:
    - `setTriNormsTable` (`ccMesh.cpp:419`);
    - `computePerTriangleNormals` (`:265`), also when it writes into an existing table (`:297`);
    - `transformTriNormals` (`:496`);
    - `removePerTriangleNormalIndexes` (`:2129`);
    - `invertPerTriangleNormals` (`:2163`); `invertNormals` (`:2147`) only calls it;
    - `addTriangleNormalIndexes` (`:2174`), `setTriangleNormalIndexes` (`:2180`);
    - `resize` (`:1552`), `swapTriangles` (`:1588`), `merge` (`:1127`), `fromFile_MeOnly` (`:2643`).
  - Rule: every method that writes `m_texCoords` or `m_texCoordIndexes` touches the texture-coordinates stamp.
  - Known writers: `setTexCoordinatesTable` (`ccMesh.cpp:2228`), `removePerTriangleTexCoordIndexes` (`:2283`), `addTriangleTexCoordIndexes` (`:2288`), `setTriangleTexCoordIndexes` (`:2294`), `resize`, `swapTriangles`, `merge`, `fromFile_MeOnly` (`:2612`).
  - `notifyGeometryUpdate` on a mesh touches no stamp. `ccMesh` does not override it. (designer's call)
    - Reason: it runs for changes that do not write triangle data.
    - `ccMesh::onUpdateOf(cloud)` (`ccMesh.cpp:128`–`:134`) calls it for every cloud geometry notice.
    - `refreshBB` calls it after a bounding-box read (`ccMesh.cpp:1501`; from `getBoundingBox` and `getOwnBB`).
    - `applyGLTransformation_recursive` calls it after a transformation (`ccHObject.cpp:860`).
    - A touch there rebuilds every index buffer and every expanded buffer after a vertex move.
  - Each real change behind those calls already has its own touch:
    - a vertex move touches the cloud points stamp;
    - a transformation touches the triangle-normals stamp in `transformTriNormals` (`ccMesh.cpp:496`).
  - The builder finds all writers of each member with a search for the member name. The plan lists them.
- `ccSubMesh` holds one stamp.
  - Every method that writes `m_triIndexes` touches it: `clear` (`ccSubMesh.cpp:432`), `addTriangleIndex` (`:441`, `:458`), `setTriangleIndex` (`:488`), `resize` (`:509`).
  - `createNewSubMeshFromSelection` writes `m_triIndexes` in place at `ccSubMesh.cpp:276`–`:279` and `:310`. Each place gets a touch call.
  - `setAssociatedMesh` (`ccSubMesh.cpp:46`) touches it.
  - `fromFile_MeOnly` reads `m_triIndexes` from a file (`ccSubMesh.cpp:611`). It touches it.
- Materials need no stamp. The buffers do not depend on materials. `applyGL` runs each frame (`:575`).

### Inputs that need no stamp
- The draw reads these each frame and selects buffers.
- Entity visibility: a hidden mesh is not drawn and not rebuilt. Its buffers stay.
- `showColors`, `showSF`, `showNormals`, `showTriNorms`, `showMaterials`, light state: they select which buffers the draw binds.
- Color override (`isColorOverridden`, `:429`): no color buffer is bound; `glColor` carries the color.
- Wireframe, stipple, GL transformation, clip planes: GL state only.
- Camera motion: the cached path ignores it (see "Path choice and LOD").
- Vertex visibility table: it selects the fallback path. The cache stays untouched.

### Edits that send no notice
- Some code writes data in place and calls none of the methods above.
  - Example: a write through the pointer from `getTriangleVertIndexes` (`ccMesh.cpp:1607`).
  - Example: a write into a shared table from `getTriNormsTable()` or `rgbaColors()`.
  - Example: two meshes share one normals table; a write through one mesh does not touch the other.
- Today the mesh shows such an edit on the next frame. The cache does not.
- No safety net (owner, 2026-11-25: "Try no safety net first"):
  - Do not override `prepareDisplayForRefresh` (`ccDrawableObject.h:256`) for the cache.
  - The mesh cache has the same limits as the point-cloud VBOs today.
  - Rejected for now: a `prepareDisplayForRefresh` override that touches all stamps.
- One public method on `ccGenericMesh` touches all its stamps. A tool that edits in place calls it. (designer's call)
  - `notifyGeometryUpdate` is not that notice. It touches no mesh stamp.
- Gap: an in-place edit with no notice call stays stale. Each case found gets a notice call at its source.

### Rebuild
- Direct upload, no fill, when the source array already has the buffer layout: (designer's call)
  - indexed positions (cloud point array);
  - indexed RGBA colors (cloud color array);
  - `ccMesh` indexed triangles (`m_triVertIndexes`, 3 × `unsigned`).
  - A `static_assert` on element size guards each direct upload.
- Parallel fill for all other buffers.
  - The loop runs over blocks of fixed size with an `int` block number. (designer's call)
  - Reason: MSVC OpenMP needs a signed loop variable; blocks also prevent `int` overflow on large meshes.
  - Each thread writes a separate range. No shared write target.
  - No `static` fill buffers in the cached path.
  - Guard: `#if defined(_OPENMP) && !defined(_DEBUG)`, as at `:1476`. The loop is serial otherwise. (designer's call)
- Workers never call GL. Workers can write into memory that the GL thread mapped.
- `glUnmapBuffer` that returns `GL_FALSE` is a failed rebuild. (designer's call)
  - The buffer is released. The frame uses the per-frame shader path. The next frame tries again.
  - It sets no failed mark. It logs one warning per mesh.
- Upload once per rebuilt buffer, on the GL thread.
- Element array and array buffer bindings are reset to 0 after each upload.

### Thread safety of the fill
- The GL thread waits inside the parallel region. No GL-thread writer runs during the fill.
- Workers only read. Verified read-only calls:
  - `ccScalarField::getColor` and `getValueColor` (`ccScalarField.h:205`, `:212`);
  - `ccScalarField::normalize` (`ccScalarField.cpp:72`);
  - `ccColorScale::getColorByRelativePos` (`ccColorScale.h:326`): it returns a pointer into a fixed table;
  - `ccMesh::getTriangleVertIndexes`, const overload (`ccMesh.cpp:1612`; `:1607` is the non-const one);
  - `ccMesh::getTriangleCompressedNormals` (`ccMesh.cpp:2195`), `getTriangleTexCoordinates` (`:2260`);
  - `ccSubMesh::getTriGlobalIndex`, const (`ccSubMesh.h:111`).
- Checked in CCCoreLib (`libs/qCC_db/extern/CCCoreLib/include`):
  - `ScalarField::getValue` is `const` and returns `m_offset + (*this)[index]` (`ScalarField.h:171`). It has no bounds check.
  - `PointCloudTpl::getPoint` returns `point(index)` (`PointCloudTpl.h:199`), which is `&m_points[index]` (`:544`).
  - `m_points` is one contiguous vector. This permits the direct upload of positions.
- `getValueColor` returns a pointer to shared constant data. Each worker copies the 3 bytes at once.
- Workers do not copy `std::shared_ptr` objects. The GL thread takes raw pointers before the loop.
- Workers do not call `_getTriangle` or `getNextTriangle`. Those use per-object temporaries.
- A tool thread that writes source data during a draw is an existing race. The cache does not add a lock.
  - The stamp read before the fill makes the cache rebuild after the tool's final notice.

### Draw
- The cached draw runs at step 8 of the frame order in "Path choice and LOD".
  - Bind buffers, set attribute pointers, draw, disable arrays.
  - Reset `GL_ARRAY_BUFFER` and `GL_ELEMENT_ARRAY_BUFFER` bindings to 0.
- The needed buffers come from the layout and the flags of evaluation A (`glParams`, `showTriNormals`, `showTextures`).
- Step 4 and step 8 each leave both bindings at 0, also when step 4 fails.
- Reason for the reset: the per-frame path passes a client pointer to `glDrawElements` (`:801`). A bound element buffer breaks it.
- Triangles: `glDrawElements(GL_TRIANGLES)`, or `glDrawArrays(GL_TRIANGLES)` for a `ccMesh` in the expanded layout.
- Normals: the vertex-normal buffer, or the triangle-normal buffer when `showTriNormals` is true (`:704`).
- Entity picking: position and index buffers only. `glColor` carries the picking color, as today (`:404`).
- Triangle picking (`:1477`) reads CPU data. It does not use the cache.
- Wireframe: `glDrawElements(GL_LINES)` with the wire index buffer. (designer's call)
  - Rejected: `glPolygonMode(GL_LINE)`. Face culling and stipple act differently on it.
- LOD: the cached path has none. It draws the full mesh on every frame, also during camera motion.
  - Owner, 2026-11-25: "Do it like blender". Blender draws full cached meshes while the camera moves.
  - The cached path ignores `decimateMeshOnMove` and `minLODTriangleCount`.
  - The fallback path and the failure path keep today's LOD.
  - Rejected: a LOD index buffer in the cache.
- LOD control (owner, 2026-11-25): keep it, and change its tooltip.
  - Control: `decimateMeshBox` (`libs/CCAppCommon/ui/displaySettingsDlg.ui:717`).
  - It has a `statusTip` (`:719`) and a `whatsThis` (`:722`). It has no `toolTip` property.
  - Today both say: "Automatically decimate big meshes when moved".
  - The builder adds a `toolTip` property. Its text says the control applies only to meshes that cannot use the GPU cache.
  - The builder sets `statusTip` and `whatsThis` to the same text. (designer's call)
  - Each fallback follow-up ticket says: remove the control once no mesh uses the fallback path.

### Buffer life
- Release the buffers of a mesh when:
  - the mesh is deleted;
  - the mesh's display changes: `ccGenericMesh` overrides `setDisplay` and `removeFromDisplay`, as the cloud does (`ccPointCloud.cpp:701`, `:6324`).
- A `ccSubMesh` releases only its index cache.
- A released buffer is rebuilt on the next draw that needs it. A sub-mesh can therefore use a parent on another display.
- Shared contexts:
  - Each buffer stores the share group of the context that built it (`QOpenGLContext::shareGroup()`).
  - A draw in another share group releases and rebuilds the buffer. (designer's call)
  - A buffer is usable only when the share group pointer matches and `isCreated()` is true.
  - Reason: a new group can get the address of a dead one. Qt sets the buffer id to 0 when its group dies, so `isCreated()` is then false.
- Destroy with no current context:
  - Cases: static primitives that never get `setDisplay` and die at static destruction, after the GL contexts.
    - Label marker sphere (`cc2DLabel.cpp:1045`, drawn at `:1198`).
    - Clip box arrows and torus (`ccClipBox.cpp:37`–`:39`).
    - Normal symbol of planar entities (`ccPlanarEntityInterface.cpp:16`–`:17`).
    - Polyline arrow (`ccPolyline.cpp:171`).
  - Case: a mesh deleted while no context is current.
  - Rule: the cache frees a GL buffer only through its `QOpenGLBuffer`. It makes no direct `glDeleteBuffers` call. (designer's call)
  - Rule: a cache destructor never makes a context current and never needs one. (designer's call)
  - Checked in the Qt 6.11.2 source (`M:\Qt\6.11.2\Src\qtbase`):
    - `~QOpenGLBuffer` calls `destroy()`, which calls `guard->free()` (`src/opengl/qopenglbuffer.cpp:173`, `:319`).
    - `QOpenGLSharedResource::free()` with a live group and no current context only queues the delete (`src/gui/kernel/qopenglcontext.cpp:1177`).
    - The group cleanup sets each resource id to 0 and its group to null (`qopenglcontext.cpp:1099`; `qopenglcontext_p.h:82`).
    - `free()` with a null group deletes only the guard object. It makes no GL call.
  - Result: both cases are safe with `QOpenGLBuffer`. The tests below confirm it at run time.
- `ccGenericMesh::ReleaseOpenGLRessources` (`:213`) is static and runs at application quit (`ccApplicationBase.cpp:141`). It does not release per-mesh caches. It keeps its present content.
- Buffer size: (designer's call)
  - Problem: `QOpenGLBuffer::allocate` and `write` take an `int`. An expanded position buffer passes 2 GB at about 59.6 million triangles.
  - The cache sizes and fills buffers with `glBufferData` and `glBufferSubData` (`GLsizeiptr`), on the bound `QOpenGLBuffer`.
  - The cache keeps its own byte count. It does not call `QOpenGLBuffer::size()`.
  - `glGetError` after the allocation detects `GL_OUT_OF_MEMORY`.
  - Limit that stays: one draw call takes a `GLsizei` count, so at most 2147483647 entries (about 715 million triangles).
  - A mesh above that limit sets the failed mark.
- Failed marks: (designer's call)
  - Each cache object has one failed mark: one on the vertex cache of a `ccMesh`, one on each index cache.
  - The draw that runs the failing rebuild sets the mark. That can be the draw of the parent or of a sub-mesh.
  - A GPU or CPU allocation failure sets the mark of the cache object that owns the buffer.
  - Setting a mark releases all buffers of that cache object only.
    - No draw holds a buffer between draws, so a release cannot break a sibling.
  - A set vertex cache mark sends the parent and all its sub-meshes to the per-frame shader path.
    - Each of them reads the mark in its own candidate test.
  - A set index cache mark sends only its own mesh to the per-frame shader path.
  - Each new mark logs one warning with the mesh name and the reason.
  - A mark stores the stamp values it saw at the failure.
    - Vertex cache mark: the three cloud stamps and the three `ccMesh` stamps.
    - Index cache mark: the triangles stamp and, for a sub-mesh, the sub-mesh stamp.
  - The candidate test clears a mark when one of those values differs. Any draw of the parent or a sub-mesh can do this.
  - A release of the cache object for a display change also clears its mark.
  - The mark test needs no display flags. It has no order dependency on evaluation A.
  - A failed mesh keeps today's LOD.

## Tests
- Framework: Qt Test with `add_test`, as in `libs/qCC_io/test/CMakeLists.txt`. New directory `libs/qCC_db/test`. (designer's call)
- Unit, no GL: a stamp changes on each listed touch site and never repeats a value.
- Unit, no GL: two new sources hold different stamp values.
- Unit, no GL: a copied `ccScalarField` takes a new stamp value.
- Unit, no GL: each writer in the "known writers" lists changes its stamp, including the in-place writers.
- Unit, no GL: `ccColorScale::update()` changes the color scale stamp.
- Stress, no GL: many threads call `touch()` while one thread calls `current()`; no touch is lost after the last write.
  - MSVC has no thread sanitizer, and x64 hides a wrong memory order. The stress test cannot find that fault on Windows.
  - Cover for that: `touch()` and `current()` each exist in one place, and the review checks their memory orders against this file.
  - A build with a thread sanitizer on another toolchain runs the stress test when such a build exists.
- Unit, no GL: two DLLs get values from the same sequence (a test plugin or a second test library calls the exported function).
- Unit, no GL: copy construction, copy assignment and move of a stamp each give the target a new value.
- Unit, no GL: a short color table, a short normals table and a short SF each fail the source size check.
- Unit, no GL: a triangle with a vertex number past the cloud size fails the range check.
- Unit, no GL: the parallel fill writes the same bytes as a serial fill, for each buffer and layout.
- Unit, no GL: indexed and expanded buffers give the same triangle list as today's per-frame fill.
- Unit, no GL: a sub-mesh index buffer matches its parent's vertex numbers, in both layouts.
- GL, offscreen (`QOffscreenSurface`): the cached path renders the same image as the per-frame shader path.
  - Modes: no color, RGB, SF, vertex normals, triangle normals, picking, wireframe, texture, color override, sub-mesh.
  - LOD: during camera motion, the cached path draws the same image as a still frame.
  - LOD, textured mesh with a low `minLODTriangleCount`: the texture stays during motion.
  - LOD, wireframe mesh with a low `minLODTriangleCount`: the wireframe stays during motion.
  - LOD, fallback mesh with a low `minLODTriangleCount`: it draws points during motion, as today.
- GL, offscreen: after each kind of change in "Stamps and where they are touched", the next frame shows the new data.
- GL, offscreen: an SF display range change and a color scale change each show on the next frame.
- GL, offscreen: an in-place edit of a relative color scale shows on the next frame.
- GL, offscreen: the cache counts rebuilds per buffer. Each kind of change rebuilds only the buffers that depend on it.
  - A vertex move rebuilds positions only (indexed layout). It does not rebuild colors, normals or indexes.
  - `applyGLTransformation_recursive` rebuilds positions, vertex normals and triangle normals only. It rebuilds no index buffer.
  - `getOwnBB` after a vertex move adds no rebuild.
  - A layout toggle back to a built layout causes zero rebuilds.
  - An entity-picking pass causes zero rebuilds.
  - Two views in one share group cause zero rebuilds on the second view.
- GL, offscreen: two meshes on one cloud both rebuild after one cloud change.
- GL, offscreen: a sub-mesh draws correctly when its parent was never drawn.
- GL, offscreen: a parent vertex-buffer failure seen in a sub-mesh draw sends the parent and all sub-meshes to the per-frame path.
- GL, offscreen: `setDisplay` and `removeFromDisplay` release the buffers; the next draw rebuilds them.
- GL, offscreen: a `glUnmapBuffer` failure (injected) draws through the per-frame path and tries again on the next frame.
- GL, offscreen: a short color table or a short SF draws through the per-frame path and logs one warning.
- GL, offscreen: both buffer bindings are 0 after a normal draw and after each failed step 4.
- GL, offscreen: a draw in a second share group releases and rebuilds the buffers.
- GL, offscreen: an injected allocation failure sets the failed mark, logs one warning, and draws through the per-frame path.
- GL, offscreen: a failed mark clears after a release and after a change of one of its stored stamp values.
- GL, offscreen: a mesh with built buffers is deleted with no current context; no crash.
- GL, offscreen: a mesh with built buffers is deleted after its context is destroyed; no crash.
- Manual: the application exits with no crash after it drew a label marker, a clip box and a polyline arrow.
- GL, offscreen: a draw with a client-pointer `glDrawElements` after a cached draw still works.
- A GL test skips (`QSKIP`) when no context can be created.
  - An environment variable makes a missing context a failure instead of a skip. (designer's call)
  - The work is not done until one run on Windows reports the GL suite with zero skipped tests.
- Image comparison rule: the two images are equal in every pixel and channel. (designer's call)
  - Both paths send the same vertex data through the same program on the same driver.
  - A tolerance needs a measured reason, written in the plan.
- Timing: CPU time inside `drawMeOnly` for one static mesh, cached path on and off, at the same view.
- Timing: the same for a mesh whose points change every frame (anti-goal 3).

## Left to the builder
- The class, struct and method names.
- Where each cache lives (a member or a separate owned class).
- The exact home of the generic helpers, inside the rule in Constraints.
- The staging memory for a fill: a mapped buffer or a CPU array. Peak extra CPU memory must stay below one buffer.
- The block size of the parallel loop.
- The buffer usage hint.
- Whether the SF color buffer stores 3 or 4 bytes per entry, if the picture stays the same.
- When to release a buffer that no draw has used for some time.
- How the wire buffer for a `ccMesh` in the expanded layout is produced.

## Follow-up tickets to file
- Fallback path: hidden vertices (`visibilityFiltering`).
- Fallback path: many materials or textures (`!uniqueMaterial`), which includes most textured sub-meshes.
- Fallback path: SF with hidden values (`sfMayHaveHiddenValues`).
- Point-cloud VBOs stay stale after an in-place edit of a relative color scale (same cause; the cloud path is out of scope here).
- Per-frame shader path reads past the end of a short per-point array (`:672`, `:689`, `:727`).
- SF colors computed in the shader from SF values (`ccGLSL::ATTR_SF_FLAG` exists): removes the rebuild on range changes.
- Spatial blocks with frustum culling for very large meshes (Blender's sculpt-mode model, reference only).

## Glossary
- **VBO**: the GPU buffer that the cache keeps between frames.
- **Index buffer**: the GPU buffer of vertex numbers per triangle; lets triangles share vertices.
- **Indexed layout / expanded layout**: the two cache shapes; the second exists because per-triangle normals and texture coordinates cannot share vertices.
- **Vertex cache / index cache**: the two owners of buffers; the split is what lets a sub-mesh hold index buffers only.
- **Change stamp**: the value the cache compares to know a buffer is stale; unique values also detect a replaced source.
- **Evaluation A / evaluation B**: the display-flag computation with LOD off, and with today's LOD; the pair keeps LOD away from cached meshes only.
- **Failed mark**: the per-mesh state that sends a mesh to the per-frame shader path after an allocation failure.
- **Cache candidate**: a mesh that may use the cached path; the test that decides whether LOD is forced off.
- **Touch**: the cheap notice a writer gives a stamp; the reason a per-point write stays fast.
- **Stale**: built from source data that has since changed; the state that triggers a rebuild.
- **Safety net**: a coarse refresh notice that would touch all stamps; the owner chose to try without it first.
- **Per-frame shader path**: today's chunk loop; the reference picture and the path after a cache failure.
- **Fallback path**: the `glBegin` path; out of scope, named so that it is not confused with the per-frame shader path.
- **LUT texture**: the GPU table that turns a compressed normal index into a normal; the reason the normal attribute is one float.
- **Chunk (`ccChunk`)**: today's unit of fill and upload; the cache removes it from the mesh path.
- **Block**: the unit of the parallel fill loop; it gives each thread its own write range.
- **Staging memory**: where a fill writes before the data is on the GPU.
- **Share group**: the set of GL contexts that see the same buffers; the test for whether a cached buffer is usable.
- **Element array binding**: the GL state that names the active index buffer; it must be 0 for client-pointer draws.
- **Entity picking**: the mode that draws each entity in a unique color to find what the user clicked.
- **Triangle picking**: the CPU search for the clicked triangle; named to show it is outside the cache.
- **LOD / `decimStep`**: drawing only the vertices of every n-th triangle, as points, while the camera moves; the cached path drops it.
- **Sub-mesh (`ccSubMesh`)**: a mesh made of a subset of a parent mesh's triangles; the reason the parent's vertex buffers are shared.
- **Local / global triangle number**: a triangle's position in the sub-mesh or in the parent; the index remap converts one to the other.
- **SF**: scalar field; one value per vertex, shown as a color through a color scale.
- **Hidden values**: SF values that are not drawn when grey display of NaN is off; they force the fallback path.
- **Stipple**: the pixel mask for see-through meshes; GL state that the cache does not touch.
