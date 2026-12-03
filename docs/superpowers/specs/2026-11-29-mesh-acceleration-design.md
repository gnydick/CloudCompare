# Mesh acceleration: every technique, implemented and tested

## Owner rulings (2026-11-29, verbatim)
- "let's get the mesh acceleration finished"
- "finished means all acceleration techniques are implemented and tested for meshes"
- "shouldn't we keep the decimate setting just in case?" → controller: yes; the `glBegin` fallback stays for hidden SF values, no shader, and GPU errors. #7 and #9 no longer remove `decimateMeshBox` / `decimateMeshOnMove`.
- "fewer triangles drawn while moving would be optional on the fast path, right?" → yes; "default high, like clouds".

- List confirmed: "that list is complete, go".
- Many small meshes (#59): "Measure first": make each mesh cheaper, measure 30,000 small meshes, batch only if a frame takes more than 10 ms.
- Budget: "Yes, give way": a hidden object gives its VRAM to a visible object of a worse rank.
- "Triangles drawn while moving" default: "Measured count": the count the owner's GPU draws in 10 ms (100M until measured).
- Lit picture rule for #7 and #9: owner asked "why would colors differ"; measured cause: the upstream light shader (`ccGLSLHelper.cpp:259-303`) differs from the built-in light (sun as a near point, colour times the whole light sum, both sides added); report `.superpowers/sdd/mesh-acceleration/lit-diagnosis.md`. Owner chose "Keep shader look": the #11 "Split check" applies (coverage equals `glBegin`; colours equal the shader).
- #63 normals as lines: "Draw from GPU": draw the normal lines from GPU buffers, not only verify.
- #29 unused buffer kinds (for example the wireframe index buffer after leaving wireframe): "Only when needed": they stay until the budget needs the room; the timed release is withdrawn.
- Textures: "textures need to stay in vram always"; then "Count, never evict": texture bytes count in the budget total and are never eviction targets.

## Techniques (confirmed)
1. GPU cache: done (#3).
2. GPU memory budget and priority: done (#112).
3. Every mesh on the cached path: #7 (hidden vertices), #9 (several materials or textures).
   - Hidden SF values are done: #11 "Mesh GPU cache: scalar fields with hidden values still use the slow path" (closed).
4. Fewer triangles while moving on the cached path: a "Triangles drawn while moving" setting.
5. Frustum culling with spatial blocks: #19.
6. Many small meshes in fewer draw calls: #59.
7. Normals as lines from GPU buffers: #63.
- Each technique has tests and a measurement.

## Basis
- Fork: gnydick/CloudCompare. Branch: `cloud-render-perf`.
- Budget design already built: `docs/superpowers/specs/2026-11-28-gpu-memory-qos-design.md` (#112).
- Every statement on the code: read in the code on 2026-11-29, not run.
- Line numbers are of the branch at HEAD `b31a393b` on 2026-11-29. Paths are under `libs/qCC_db` unless a path says other.
- The #112 panel fix is in HEAD. Plan on top of it. (controller's call)
  - A refused family calls `releaseFamilyForSlowPath` (`ccGenericMesh.cpp:573-579`). 3a and 3b edit that branch.
- Code of other projects is a reference only. No code is copied.

## Findings
- F1. Hidden SF values already draw from the cache (commit `e9138226`, `src/ccGenericMesh.cpp:676-687`).
  - Such a mesh uses `glBegin` only when the cached draw is not possible (`:371`, `:955-963`).
- F2. "Draw normals as lines" is a property of a point cloud, not of a mesh.
  - Draw: `src/ccPointCloud.cpp:4884-4887`, `:7564-7603`. UI: `qCC/db_tree/ccPropertiesTreeDelegate.cpp:636`.
  - For a mesh, the user sets it on the vertices cloud of the mesh.
- F3. The budget key is the focus flag, then the rank (`src/ccGLMemoryResidency.cpp:149-158`).
  - So a hidden object of a better rank keeps its VRAM today.
- F4. The lit shader picture differs from the lit `glBegin` picture in every covered pixel (measured).
  - Report: `.superpowers/sdd/mesh-acceleration/lit-diagnosis.md`. Light off: 0 pixels differ.
- F5. The residency cost per draw grows with the object count.
  - #116 "GPU memory list: per-draw cost grows with the number of meshes": 15.7 ms per frame at 4000 meshes.
- F6. Material textures are GL objects outside the budget (`src/ccMaterial.cpp:201-225`, `:279-297`).
  - The GL texture store is `ccMaterialDB::openGLTextures` (`include/ccMaterialDB.h:151-175`).

## Scope
- In: techniques 3 to 7; the budget changes of the rulings (hidden gives way, unused kinds, textures).
- Out: #110 "Auto-adjust what clouds and meshes draw while moving to keep a target frame rate".
- Out: changes to the `glBegin` fallback and to the per-frame shader path.
- Out: a change of the light shader. The shader look is the reference (owner: "Keep shader look").

## Rules for every technique
### Picture rule
- R1. Light off: the cached picture equals the `glBegin` picture in every pixel and channel.
- R2. Light on: the Split check.
  - Coverage: the drawn pixels equal the `glBegin` picture exactly.
  - Colour: the pixels equal the shader picture of a mesh made of only the drawn triangles.
- R3. A still frame never shows a reduced picture. Only a moving frame can draw fewer triangles.
- R4. A culled draw equals the draw with culling off in every pixel and channel.
- R5. Entity picking follows R1.

### Budget rule
- B1. Every new GPU buffer is a kind of a cache class. No buffer exists outside the caches.
- B2. The draw reserves once for the family, before any build (`ccGenericMesh.cpp:715-724`). This stays.
- B3. A refused or evicted family draws from RAM: the per-frame shader path, or `glBegin` for a filtered mesh.
- B4. CPU tables (kept list, run table, block boxes) hold no GPU bytes. They are not in the budget.
- B5. An optional buffer never evicts its own family (see technique 4).

### Test rule
- T1. Every GL offscreen test calls `FitViewToObjects` first (`test/ViewFitHelpers.h`).
  - The pivot is the centre of the box of the displayed objects.
  - The camera is zoomed out until every object is fully in view.
- T2. A partial-view test starts from that view. It zooms in toward the pivot only.
- T3. Each picture test compares three draws: cached, `glBegin`, and cached after a release and a rebuild.
- T4. Each fresh-picture test changes one input and checks the next frame.

### Measurement rule
- M1. One machine, idle, Release build, serial runs, alternate order (before, after, before, after).
- M2. Report the median of the frames after the warm-up frame, with the configuration.
- M3. The program is `test/BenchMeshDraw.cpp`, extended per technique. It is run by hand.
- M4. New counters go in `CC_GL_DRAW_STATS_FIELDS` (`include/ccGLDrawStats.h`). (controller's call)
  - `meshDrawCalls`, `trianglesSent`, `meshBlocksDrawn`, `meshBlocksTotal`, `meshRuns`.
  - A `static_assert` guards the list (`ccGLDrawStats.h:35-58`, `:116`).

## Shared base: the draw sequence
- Techniques 3, 4 and 5 all change which triangles one draw sends. One structure serves them.
- The draw sequence of a mesh is the ordered list of the local triangle numbers that a draw sends.
- Three sequences per index cache:
  - Full: every triangle, in mesh order (implicit, no list).
  - Kept: the triangles that pass the filters, in mesh order (the kept list of #11, `include/ccMeshGLCache.h:427-436`).
  - Moving: every N-th entry of Full or Kept (technique 4).
- Each sequence has its index kinds (triangles and wire, indexed and expanded).
- Each sequence has two CPU tables, made on demand and stamped:
  - the run table (technique 3, #9);
  - the block boxes (technique 5).
- The tables live in `ccMeshIndexCache`, beside `KeptList`. (controller's call)
- Generic code goes in the shared homes: `ccMeshBufferFill` (fills), `ccBlockBoxes` (boxes, ranges).
- One draw routine takes: the sequence, its runs, its visible block ranges. It replaces `DrawFromCaches` (`:847`).
- Offsets of runs and block ranges count triangles. A wire kind scales them to its index entries per triangle. (controller's call)

## Budget changes
### B-1: cost per draw (#116)
- #116 "GPU memory list: per-draw cost grows with the number of meshes" is built as its ticket says.
- It is first: every later budget change edits the same class.

### B-2: a hidden object gives way (owner: "Yes, give way")
- Today: see F3.
- Each holder gets a shown flag.
  - `markDrawn` sets it. It stores the view and the frame of the draw. (controller's call)
  - It clears at the end of a paint of that view, when the holder did not draw in that paint.
  - B-2 needs its own end-of-paint check. The claim check does not serve it.
    - The claim check runs at the next `beginFrame` (`src/ccGLMemoryResidency.cpp:32`).
    - It covers only holders with an open claim (`include/ccGLMemoryResidency.h:57-60`).
  - A paint has two boundaries: `beginResidencyFrame` (`ccGLWindowInterface.cpp:5382`) and `endResidencyFrame` (`:5401`).
    - Each runs once per paint, not once per eye.
  - A holder of a view that never paints again clears after `ClaimExpiryFrames` frames, as claims do.
  - A picking draw opens no residency frame. So it never clears the flag.
  - Clouds get the flag too. They call `markDrawn` in `ccPointCloud::drawMeOnly`. (controller's call)
- New order key: shown first, then focus, then rank. (controller's call on shown before focus)
  - Reason: VRAM of a hidden object draws nothing, also when the object is selected.
- A hidden object is released only when a shown asker needs its room. It is not released at once.
- A target whose view does not draw again releases at the end of that paint (`releaseRequested`, `ccGLWindowInterface.cpp:5413`).
- A hidden object that is shown again asks by the normal rules. It rebuilds at that draw.
- A mesh that is fully out of view still calls `markDrawn`. It counts as shown.
- This closes the first left part of #29 "Mesh GPU cache: no buffer eviction for hidden meshes".
- Tests (no GL): a hidden holder of rank 1 is a target of a shown asker of rank 5.
- Tests (no GL): a shown holder of rank 1 is not a target; a hidden holder with room free keeps its bytes.
- Tests (no GL): two views; a holder drawn in one view only stays shown. The draw order does not change a result.
- Tests (GL): hide a resident mesh, draw a refused mesh: the refused mesh becomes resident.
- Measurement: none (a rule change). The #116 timing test stays flat.

### B-3: unused buffer kinds (owner: "Only when needed")
- Today: a cache keeps every kind it ever built (both layouts, wire, filtered kinds).
- Scope: the mesh caches and `ccPointCloudGLCache`. (controller's call)
  - Technique 7 needs `NormalVector` to be an unused kind.
  - The legacy cloud VBO path (`m_vboManager`) is out.
- An unused kind: no draw of the family asked for it in the last ended paint in which the family drew.
- An unused kind stays in VRAM while the budget has room. No timer exists.
- When an asker needs room, the order is:
  1. the free room;
  2. the unused kinds of every object, least important object first;
  3. whole objects that are less important than the asker (today's rule).
- An asker also gives its own unused kinds before it is refused.
- A release of unused kinds follows the eviction timing: at the next draw of the owner, or at the end of the paint.
- All-or-none stays: an object has every kind that its draws ask for, or none.
- Each cache records the frame of the last ask per kind. The residency reads the unused bytes of a holder.
- The mechanism is the builder's choice (for example a trim callback beside the release callback).
- The Moving kinds of technique 4 are unused after the view stops. So a stop and a new move build nothing.
- This closes item 3 of #29. Item 1 of #29 (the timed release) is withdrawn.
- Tests (no GL): unused bytes are named before a whole object; an object of a better rank loses only unused kinds.
- Tests (GL): leave wireframe; the wire kind stays with room free; it goes when another mesh needs the room.
- Tests (GL): the picture after a trim equals the picture before (R1).

### B-4: texture bytes (owner: "Count, never evict")
- Today: see F6. A texture is made at the first `getTextureID` and kept in the material store.
- One process holder counts the bytes of every material texture: width times height times 4. (controller's call)
- GL textures are one per file name, process-wide (`include/ccMaterialDB.h:151-175`). So the holder counts each file once.
- The holder counts in `ccMaterialDB`, at five points. (controller's call)
  - It adds the bytes at `addOpenGLTexture` (`:151`).
  - It gives them back at `onFileChanged` (`:69`), `removeTexture` (`:147`), `removeOpenGLTexture` (`:159`) and `releaseAllOpenGLTextures` (`:171`).
- This holder is pinned: its ask always succeeds, and it is never an eviction target.
- After a texture is added, the budget trims buffers to the limit (`trimToLimit`), least important first.
- Textures alone above the limit: every buffer object is evicted; one log line says so; textures stay.
- The pinned holder has no rank and no panel row. Its bytes are in the total in use.
- A "Textures" figure beside the total in the panel is the panel owner's choice.
- Other GL textures (the normal LUT, colour ramps) are not counted here. (controller's call)
- Tests (no GL): a pinned ask above the room succeeds and names buffer targets; a pinned holder is never a target.
- Tests (GL): a textured mesh adds its texture bytes to `inUse()`; `ReleaseTextures` gives them back.
- Tests (GL): a texture that fills the budget sends a cloud to RAM; the texture still draws.
- Measurement: the texture bytes of the owner's textured files, from the log.

## Technique 3a: hidden vertices on the cached path (#7)
- Ticket: #7 "Mesh GPU cache: meshes with hidden vertices still use the slow path".

### Today
- A visibility table as large as the cloud sets `visibilityFiltering` (`ccGenericMesh.cpp:279`).
- That flag refuses the cache (`:365`). The mesh then draws with `glBegin` (`:371`, `:1477`).
- `glBegin` skips a triangle when one of its 3 vertices is not `POINT_VISIBLE` (`:1492-1501`).
- The visibility table has no change stamp (`include/ccGenericPointCloud.h:168-176`, `:303`).
- The non-const getter gives a mutable reference. 12 call sites in the app use it.

### Approaches
- A. One kept list for both filters (hidden SF values and hidden vertices). The index kinds of #11 serve it.
  - Good: equal coverage by construction; no new buffer kind; the draw code of #11 is reused.
  - Bad: each change of the table rebuilds the kept list and its index buffer on the CPU.
- B. A per-vertex visibility attribute and a `discard` in the shader.
  - Good: a table change is one small upload.
  - Bad: edge pixels differ from `glBegin`; rejected for #11 for the same reason.
- C. No stamp: hash the table on each frame, then A.
  - Good: sees every write, also a write with no notice.
  - Bad: a cost on every frame for every mesh with a table.

### Chosen: A
- New flag `filterHiddenVertices = visibilityFiltering`. It leaves `cacheRefused`.
- `fallBackDisplay = cacheRefused || filterHiddenSF || filterHiddenVertices`. So a RAM draw still uses `glBegin`.
- The kept test of one triangle, in the order of `glBegin` (`:1492-1516`):
  - all 3 vertices are `POINT_VISIBLE`, when the vertex filter is on;
  - all 3 vertices have a colour in the SF, when the SF filter is on.
- `ccMeshBufferFill::KeptTriangles` takes the two filters (`src/ccMeshBufferFill.cpp:457`).
- The SF kinds are renamed to filtered kinds, for example `TrianglesIndexedKept`. (controller's call)
- New stamp `visibilityStamp` on `ccGenericPointCloud`. (controller's call)
  - Touched by `resetVisibilityArray`, `invertVisibilityArray`, `unallocateVisibilityArray`, the file load.
  - Touched by the non-const `getTheVisibilityArray()`: a non-const access counts as a write.
  - Touched by `ccPointCloud::touchAllStamps` (for example `swapPoints`, `ccPointCloud.cpp:2847`) and by `ccGenericPointCloud::clear` (`ccGenericPointCloud.cpp:63`). (controller's call)
  - `hidePointsByScalarValue` writes after `resetVisibilityArray` (`ccPointCloud.cpp:4921-4941`). That is covered: no draw runs between.
  - Rule to build: every read of the table in a draw path goes through a const reference. Else each frame touches the stamp and rebuilds.
  - Today these draw-path sites call the non-const getter:
    - `ccGenericMesh.cpp:279` (the `ccPointCloud& vertices` argument) and `:983`;
    - `ccSubMesh.cpp:215`;
    - `ccPolyline.cpp:240` and `:980`.
- A caller that keeps the reference and writes later sends no notice.
  - That case belongs to #23 "Find app and plugin code that edits clouds or SFs in place with no change notice".
  - The workaround is the Display menu item "Refresh GPU cache".
- The kept list stamps become: triangles, sub-mesh, SF, colour scale, visibility.

### Budget
- No new kind. The filtered kinds are in the family reserve already.
- A filtered mesh that is refused draws with `glBegin` (B3). The decimate setting helps there.

### Tests
- No GL: the kept list of a table with hidden vertices equals a brute-force list; serial equals parallel.
- No GL: both filters on; the list equals the triangles that pass both.
- No GL: each writer of the table touches the stamp (extend `TestSourceStamps.cpp`).
- Flags: `TestMeshDisplayFlags.cpp`: a table no longer sets `cacheRefused`.
- GL: R1, R2 and R5 for: indexed, expanded, wire, sub-mesh, hidden SF together, every vertex hidden.
- GL: fresh picture: hide one more vertex; the next frame shows it (`TestMeshCacheFreshness.cpp`).
- GL: `lastDrawPath()` is `Cached` for a mesh with a table.

### Measurement
- A grid mesh of 10M triangles, 30 % of the vertices hidden: `glBegin` against cached, still frame.
- The rebuild time of one table change.

## Technique 3b: several materials or textures on the cached path (#9)
- Ticket: #9 "Mesh GPU cache: meshes with several materials or textures still use the slow path".

### Today
- `uniqueMaterial` is true only when every triangle has one material index (`ccGenericMesh.cpp:188-217`, `:338`).
- Materials or textures shown without `uniqueMaterial` refuse the cache (`:365-366`).
- The cached draw applies one material and one texture for the whole mesh (`:1171-1187`).
- `glBegin` changes the material and the texture when the index of a triangle changes (`:1547-1599`).
  - An index below 0 applies the default material (`:1592-1595`).
  - A texture ID of 0 disables `GL_TEXTURE_2D` (`:1572-1579`).
- Blending is on in a normal draw (`:1073`). So the triangle order can change the picture.
- A sub-mesh takes `hasUniqueMaterial` from its parent (`src/ccSubMesh.cpp:382-387`).
- The material index table has no change stamp. Its writers call `resetHasUniqueMaterial` (`src/ccMesh.cpp`).
- Not measured: the textured `glBegin` picture against the textured shader picture with the light off.

### Approaches
- A. A run table. A run is a range of the draw sequence with one material index. One draw call per run.
  - Good: the same triangles in the same order as `glBegin`; no new GPU bytes.
  - Bad: a mesh whose materials alternate triangle by triangle has many runs.
- B. One index buffer per material (the triangles sorted by material).
  - Good: one draw call per material, whatever the triangle order.
  - Bad: the draw order changes; a `ccMesh` in the expanded layout gets an index buffer it does not have today.
- C. One draw for all materials: a texture array and a material index per vertex.
  - Good: the fewest draw calls.
  - Bad: needs GL 3.0 and new shaders; the context is GL 2.1.

### Chosen: A
- The run table is per sequence: entries of (first entry, entry count, material index).
- It is made in one parallel scan. It is made again when a stamp differs.
  - Stamps: triangles, sub-mesh, the kept list stamps, and a new `materialIndexStamp` of `ccMesh`.
  - `resetHasUniqueMaterial()` touches the new stamp. (controller's call)
  - The builder adds the touch to the writers that do not call it (swap `ccMesh.cpp:1635`, removal `:2100`).
  - The one outside writer is `PlyFilter.cpp:2004`. It calls `setTriangleMtlIndexesTable`, which calls `resetHasUniqueMaterial` (`ccMesh.cpp:2411`).
  - So the touch there, with swap and removal, covers every writer.
- A draw with materials or textures shown sends one draw call per run, in sequence order:
  - the Full sequence of a `ccMesh` in the expanded layout, with no wire: `glDrawArrays(first, count)`;
  - every other case: `glDrawElements` with an offset into the index buffer of the sequence. (controller's call)
- Each run makes the state calls of the `glBegin` loop (`:1547-1599`).
  - `applyGL` takes the arguments of today's cached call (`:1176`), not those of `glBegin` (`:1593`, `:1595`). (controller's call)
  - Reason: the shader look is the reference. With the light on, the diffuse term changes the colour.
  - Keep the texture bind and unbind rules of `glBegin`, and its default material for an index below 0.
- A run with no valid texture uses the program without the texture attribute. (controller's call)
- `uniqueMaterial` stays a flag. It is then the case of one run.
- A sub-mesh uses the runs of its own sequence. A sub-mesh with one material has one run.
- Entity picking has one run.
- No limit on the run count. (controller's call)
  - The measurement reports the run count of real files. Approach B is the follow-up for too many runs.
- First task: measure the textured picture, `glBegin` against the shader, light off, one material.
  - Equal: R1 holds for textures.
  - Not equal: the builder stops. The controller asks the owner (see "Open for the owner").
- Also draw an untextured mesh of 2 materials with the light off. It shows R1 for materials before the build. (controller's call)

### Budget
- No new buffer kind. The run table is a CPU table (B4).
- Texture bytes: see B-4.
- #61 "Mesh GPU cache: a shared texture after one of its meshes is deleted" stays its own correctness ticket.

### Tests
- No GL: the run table equals a brute-force scan; serial equals parallel; an index below 0 is a run.
- No GL: each writer of the material index table touches the stamp.
- Flags: several materials no longer set `cacheRefused`.
- GL: R1 and R2 for: 2 materials no texture; 2 textures; a triangle with index -1; a material with texture ID 0.
  - R2 colour reference for several materials: draw each material's triangles as a single-material cached mesh, in sequence order, into one image. (controller's call)
- GL: the same with wire, with a sub-mesh, with hidden vertices, with hidden SF values.
- GL: a sub-mesh with one material of a parent with several is on the cached path.
- GL: fresh picture: change the material of one triangle; the next frame shows it.
- GL: two overlapping blended materials; the picture follows R1 (the order test).

### Measurement
- A textured mesh of 5M triangles with 16 materials in blocks: `glBegin` against cached.
- The same mesh with the materials alternating each triangle (the worst case for runs).
- The owner's textured OBJ files: the run count and the frame time.

## Technique 4: fewer triangles while moving on the cached path
- Ticket: to file (see "Tickets").

### Today
- The cached path has no reduction while the view moves (`ccGenericMesh.cpp:957`, `:580`).
- The old reduction works only off the cache: `lodWanted` (`:256-259`), the step (`:273`).
  - It draws points at the vertices of every N-th triangle (`:1404`, `:1475`). It drops textures and wire.
- Clouds have "Points drawn while moving", default 400M (`include/ccGLDecimStep.h:39`).
  - Context: `cameraMoving`, `movingCloudPointCount` (`libs/qCC_glWindow/src/ccGLWindowInterface.cpp:1912-1913`).
  - Setting: `libs/qCC_glWindow/include/ccGuiParameters.h:106-111`; row: `displaySettingsDlg.ui:764-771`.

### Approaches
- A. A stride index buffer: every N-th triangle of the sequence, drawn as triangles.
  - Good: the mesh keeps its look (colour, texture, light); the count is exact.
  - Bad: new index kinds; up to 12 bytes per drawn triangle; a rebuild when N changes.
- B. Points like the old reduction: a stride draw of the position buffer.
  - Good: no new buffer.
  - Bad: the mesh turns into dots; the owner asked for fewer triangles.
- C. A simplified mesh (true decimation), built once.
  - Good: the best look.
  - Bad: a long build; a second set of every buffer; a new algorithm or a new dependency.

### Chosen: A
- Setting: "Triangles drawn while moving", in millions, in Display settings beside the cloud row.
  - Key `movingMeshTriangleCount`, group `OpenGL`; clamp to [100000, UINT_MAX] as clouds. (controller's call)
  - Context field `movingMeshTriangleCount`. #110 can set it later.
- Default: the count that the owner's GPU draws in 10 ms. 100,000,000 until it is measured.
  - The constant sits beside `ccGLDefaultMovingCloudPointCount`.
- Step: `N = ccGLDecimStepExact(sequence count, limit)` (`include/ccGLDecimStep.h:28`). N is per drawn mesh.
- `N == 1`: the draw is the full draw. No buffer is built.
- `N > 1` and `cameraMoving`: the draw sends the Moving sequence.
- New index kinds: `TrianglesIndexedMoving`, `TrianglesExpandedMoving`, `WireIndexedMoving`, `WireExpandedMoving`.
  - Stamps: those of the source sequence, and N.
- The Moving sequence has its own run table and block boxes. So techniques 3 and 5 work while moving.
- A still frame draws the Full or Kept sequence (R3).
- Entity picking always uses Full or Kept, never Moving (R5). (controller's call)
- "Decimate meshes on move" (`decimateMeshOnMove`) gates the cached Moving draw. (controller's call)
  - Clouds work the same way (`decimateCloudOnMove`, `ccPointCloud.cpp:4006`; default high, like clouds).
  - The count sets N only.
- The old setting "decimate meshes over" keeps its meaning: meshes off the cache only.
- Not solved here: a limit that changes each frame (#110) rebuilds the Moving kinds each frame.

### Budget
- The Moving kinds are optional (B5).
  - When their bytes fit: they join the family reserve.
  - When they do not fit: the draw asks without them and sends the full sequence. The family stays resident.
  - They never name whole-object eviction targets. They can take unused kinds (B-3). (controller's call)
- The mechanism is the builder's choice (for example a room query before the reserve).
- After the view stops they are unused kinds (B-3).

### Tests
- No GL: the Moving list of a sequence is every N-th entry; its count is at or below the limit.
- GL: a still frame with a low limit equals the full picture (R3).
- GL: a moving frame with a low limit sends `ceil(count / N)` triangles (`trianglesSent`).
- GL: a moving frame with the default limit builds no Moving kind and equals the still picture.
- GL: texture and wire stay in a moving frame.
- GL: a budget with no room for the Moving kinds: the family stays resident; the draw is full.
- GL: a mesh off the cache keeps the old reduction (points), as today.
- UI: the setting saves, loads and clamps (as `movingCloudPointCount`).

### Measurement
- The default: draw time against triangle count (1M to 200M) on the owner's GPU; pick the 10 ms count.
  - Scene: one lit, RGB, indexed mesh; view T1; rules M1 and M2. (controller's call)
- A 50M triangle mesh, moving, limit 10M against no limit: frame time and `trianglesSent`.

## Technique 5: frustum culling with spatial blocks (#19)
- Ticket: #19 "Spatial blocks with frustum culling for very large meshes".

### Today
- The cached draw sends the whole mesh in one call (`ccGenericMesh.cpp:847-899`).
- Clouds cull blocks of 65,536 points in cloud order (#69):
  - boxes, view test, range merge: `include/ccBlockBoxes.h`;
  - use: `SelectBlocks` and `DrawFromGLCache` (`src/ccPointCloud.cpp:3072-3125`).
- The view test reads the GL matrices of the draw. It tests the 4 side planes only.
- The view test needs a point size state (`ccBlockBoxes.h:118-145`). A triangle draw has none.

### Approaches
- A. Blocks are ranges of the draw sequence, in sequence order. One box per block. No reorder.
  - Good: the same triangles in the same order (R4 by construction); no new GPU bytes; `ccBlockBoxes` is reused.
  - Bad: the gain depends on how compact the triangle order is. This is not measured.
- B. Sort the triangles by space into new index buffers. Blocks are compact.
  - Good: a sure gain on any mesh.
  - Bad: the draw order changes; a sort at each rebuild; 12 bytes per triangle more for an expanded `ccMesh`.
- C. Separate buffers per block (the model of the ticket; Blender sculpt mode is the reference only).
  - Good: an edit rebuilds one block.
  - Bad: the largest change; many buffer objects; CloudCompare edits are not local brush edits.

### Chosen: A, then measure
- First task: log the share of skipped blocks on the owner's mesh at three zoom levels.
  - B is a follow-up ticket only when that share is poor. B changes the draw order, so it needs the owner.
- Block size: 65,536 triangles (`ccChunk::SIZE`). (controller's call; the measurement also tries 16,384)
- One box per block of each sequence that a draw uses: the box of the vertices of its triangles.
  - Stamps: the points stamp, and the stamps of the sequence. The scan is parallel (`ccParallel::ForBlocks`).
- `ccBlockBoxes` gets a triangle variant of `Compute` and a view test with a pixel margin. (controller's call)
  - Margin: 1 pixel for triangles; half the line width plus 1 pixel for wire.
- The draw sends the visible ranges only:
  - `glMultiDrawArrays` for the Full sequence of a `ccMesh` in the expanded layout, with no wire;
  - `glMultiDrawElements` for every other case.
- With materials: the ranges are cut at the run borders. The order stays the sequence order.
- No visible block: no draw call.
- A switch `ccGenericMesh::SetBlockCullingEnabled`, on by default, for tests and measurements.
- The cull is after the residency work of the draw. So a mesh out of view stays shown (B-2).

### Budget
- No new buffer kind. The boxes are a CPU table (B4): 24 bytes per block.

### Tests
- No GL: each box holds every vertex of its block; serial equals parallel.
- No GL: the ranges cut at run borders give the same triangle set as the visible blocks.
- GL: full view (T1): all blocks drawn; the picture equals culling off.
- GL: zoomed in (T2): `meshBlocksDrawn < meshBlocksTotal`; the picture equals culling off.
- GL: a view that holds no triangle: 0 blocks, 0 draw calls.
- GL: a triangle that crosses a view edge; wire with a wide line at each edge: equal pictures.
- GL: with a GL transformation on the mesh; in entity picking; with several materials; in a moving frame.
- GL: fresh picture: move one vertex out of its box; the next frame is right.

### Measurement
- A 50M triangle mesh, zoomed in so that most of it is out of view: culling on against off.
- The share of skipped blocks at three zoom levels, for a scan mesh and for an OBJ of the owner.

## Technique 6: many small meshes (#59)
- Ticket: #59 "Mesh GPU cache: measure scenes with many small meshes".
- Owner: "Measure first": cheaper meshes, measure 30,000, batch only above 10 ms.

### Today
- Each mesh has its own vertex cache and index cache (`ccMesh.cpp:1552-1559`, `ccGenericMesh.cpp:389-396`).
- Each cached draw does: flags, residency calls, checks, one reserve, state push, program bind, one draw call.
  - Residency calls: `ccGenericMesh.cpp:565-594`. Reserve: `:715-724`.
- A primitive such as `ccPlane` is a `ccMesh`. So it has its own caches.
- Believed, not measured: 30,000 planes make about 90,000 buffer objects and 30,000 draw calls.
- Measured: see F5.
- Every mesh in the file has a panel row (#112). 30,000 rows are not measured.

### Approaches
- A. Lower the cost per mesh; no batch.
  - Good: small; every budget rule stays. Bad: the draw call count stays for meshes in view.
- B. A size threshold: a family below T triangles has no cache. It draws on the per-frame path.
  - Good: no buffer objects for tiny meshes. Bad: the draw call count stays; one upload per mesh per frame.
- C. A batch: small meshes with equal draw state share one buffer set and one draw call.
  - Good: one draw call per state group. Bad: the draw order changes; the budget needs an arena.
- D. An arena without a batch: each small cache is a range of a few large GL buffers.
  - Good: few buffer objects. Bad: the draw call count stays; holes after an eviction.

### Chosen: staged (owner ruling)
- Stage 6a: make each mesh cheaper (approach A).
  - B-1 (#116) is done before this stage.
  - Skip state calls that the last mesh already made (program, material), where the result is equal.
    - Each mesh draw pushes and pops the GL attributes. Skip only calls outside the push and pop (the program bind).
    - Keep a call when skipping it changes a pixel. (controller's call)
  - A mesh whose box is out of view makes no draw call (technique 5, one block).
  - A counter of live GL buffers, for the test of #59.
- Stage 6a measurement: 30,000 planes, view by T1, still and moving.
  - Values: frame time, draw calls, buffer objects, reserved bytes; cache on and off; the panel open and closed.
- Gate: a frame of that scene above 10 ms after 6a.
  - Gate configuration: cache on, panel closed, still and moving. The gate fails when either median is above 10 ms. (controller's call)
- Stage 6b (only when the gate fails): the batch (approach C).
  - The batch is per window. A small mesh adds itself in its draw. The window draws the batches after the scene.
  - A state group: program attributes, material, light, stipple, no texture, opaque. (controller's call)
  - Small: at most 1,024 triangles. (controller's call, tuned by the measurement)
  - A mesh with its own GL transformation has its vertices moved on the CPU; the matrix is a stamp.
  - Entity picking, a selected mesh, a blended mesh and a textured mesh draw one by one. (controller's call)
  - A change of one member rewrites its range only.
  - Budget: the batch buffer is an arena. Each member's bytes stay a holder of its own family.
    - A member is in the batch whole or not at all (all-or-none per family).
    - An evicted member leaves the batch at once. Its range is free for the next member.
    - The arena grows in steps. It shrinks at a compaction, never in the frame of an eviction.
- A slow panel with 30,000 rows gets its own ticket.

### Tests
- GL: N small meshes pin the live buffer count.
- GL: 6a: a small mesh out of view makes no draw call; pictures equal with the cache on and off.
- Residency: the #116 timing test stays flat at 1000 and 4000 meshes.
- GL: 6b: the batched picture equals the unbatched picture (R1, R2).
- GL: 6b: a change of one member shows on the next frame; a hidden member leaves the batch.
- GL: 6b: picking returns the same entity as unbatched.
- GL: 6b: an eviction of one member leaves the others resident; `inUse()` stays at or below the limit.

### Measurement
- The 30,000 plane scene: cache off, cache on, after 6a, after 6b (if built).

## Technique 7: normals as lines from GPU buffers (#63)
- Ticket: #63 "Mesh GPU cache: draw normals as lines on a cached mesh".
- Owner: "Draw from GPU".

### Today
- See F2. The cloud draws the lines at the end of its own draw (`ccPointCloud.cpp:4884-4887`).
- The lines come from RAM on every frame: `m_points` and `m_decompressedNormals` (`:7592-7600`).
- The program has a geometry shader. Without it, a CPU loop draws the lines (`:7526-7562`, `:7569-7573`).
- The upstream fixes are in the branch: `ebc7b7e1` (no geometry shader) and `921b7bad` (failed program).
- The cloud GPU cache has the kinds `Position`, `Color`, `SF`, `NormalIndex` (`include/ccPointCloudGLCache.h:44-51`).
- The normal index kind reads an 8-bit normal texture. The lines use float normals.
- Not checked: the lines on the vertices of a mesh that draws from its cache.

### Approaches
- A. The cloud GPU cache gets a float normal kind. The line program reads the cache buffers.
  - Good: the same program and the same values as today, so equal pixels; every cloud gains.
  - Bad: 12 bytes per vertex of VRAM while the lines are on; the vertices cloud is its own budget object.
- B. The line program reads `NormalIndex` and the normal texture.
  - Good: 4 bytes per vertex.
  - Bad: 8-bit normals move the line ends; the picture is not equal to today's; a new program.
- C. A mesh option "Draw normals as lines", drawn from the mesh cache.
  - Good: one budget object for the mesh and its lines.
  - Bad: a new UI row and new buffer kinds; clouds do not gain.

### Chosen: A
- Step 1 (correctness): a GL test of today's lines on the vertices of a cached mesh. No code change.
- Step 2 (performance): the GPU draw.
  - New cloud kind `NormalVector`: 3 floats per point, filled from the compressed normals in parallel.
  - Stamp: the normals stamp of the cloud (`include/ccPointCloud.h:203-207`).
  - `normalsHaveChanged` decompresses the normals and touches `m_normalsStamp` (`include/ccPointCloud.h:180-185`).
  - So RAM lines and GPU lines get the same change notice.
  - `touchAllStamps` touches `m_normalsStamp` with no `decompressNormals`. Then the GPU lines are fresh and the RAM lines are not. (controller's call)
    - The equality tests change normals through `normalsHaveChanged`.
    - A follow-up ticket covers the stale RAM copy (see "Tickets").
  - When the cloud is on its cached path and both kinds are ready: the program reads `Position` and `NormalVector`.
  - Else: today's RAM draw. Without the geometry shader: today's CPU loop.
  - The lines draw every point, with no culling and no stride. (controller's call)
- The vertices cloud of a mesh is a cloud. It uses this path with no special case.
  - It must be enabled for its lines to draw, as today. Its points then draw from the same `Position` buffer.
- Keep the RAM copy `m_decompressedNormals` while the kind is resident. (controller's call)
  - A refused or evicted cloud then draws its lines from RAM with no rebuild.

### Budget
- `NormalVector` is a kind of the cloud cache. It is in the reserve of the cloud (all-or-none).
- A cloud that is refused draws its points and its lines from RAM.
- With the lines off, the kind is an unused kind (B-3).

### Tests
- GL: step 1: a cached mesh with the lines on its vertices: no GL error, no shader warning.
- GL: step 1: the mesh stays on the cached path (`lastDrawPath()`).
- GL: the GPU lines equal the RAM lines in every pixel, on a cloud and on the vertices of a cached mesh.
- GL: fresh picture: change one normal; change the length; change the colour: the next frame shows it.
- GL: a refused cloud draws the lines from RAM; the picture is equal.
- GL: the program refused: the CPU loop draws; the picture is equal.
- Owner check: NVIDIA RTX 4090, a real mesh, the console has no shader error.

### Measurement
- A cloud and a mesh of 10M vertices: frame time with the lines on, RAM draw against GPU draw.

## #29 "Mesh GPU cache: no buffer eviction for hidden meshes": state
- Item 1 (release after a set time): withdrawn (owner: "Only when needed"). The budget is the limit.
- Item 2 (a released buffer is rebuilt at the next draw): done by #112.
- Item 3 (the unused layout): B-3.
- Item 4 (the picture stays the same): the tests of B-2 and B-3.
- A hidden mesh of a better rank: B-2.
- #29 closes when B-2 and B-3 are done.

## Order of work
- A correctness step never waits for a performance step.
- Step 0. Tooling: the mesh counters (M4) and the benchmark scenes.
- Step 1. Correctness: technique 7 step 1 (the test of today's normal lines on a cached mesh).
- Step 2. Budget: B-1 (#116), then B-2 (a hidden object gives way).
- Step 3. Performance: technique 3a (#7). It makes the kept list generic.
- Step 4. Performance: technique 3b (#9). It adds the run table.
- Step 5. Budget: B-4 (texture bytes). It follows #9, which puts more textured meshes on the cache.
- Step 6. Performance: technique 5 (#19). It adds the block boxes and the range draw.
- Step 7. Performance: technique 4. It adds the Moving sequence and measures its default.
- Step 8. Budget: B-3 (unused kinds). It follows step 7, which adds the kinds that gain most.
- Step 9. Performance: technique 7 step 2 (the GPU normal lines).
- Step 10. Performance: technique 6 (#59): stage 6a, the measurement, the gate, stage 6b if needed.
- Reasons:
  - Step 2 is early: it is small, and #116 is needed before step 10.
  - Steps 3 and 4 remove the slowest path (`glBegin`), so they come before any tuning.
  - Step 6 before step 7: the range draw is the base; the Moving sequence reuses it.
  - Step 10 is last: it has a gate, and it uses the whole-mesh cull of step 6.

## Left to the builder
- The names of the new kinds, tables and stamps.
- The mechanism of the optional reserve of the Moving kinds (B5).
- The mechanism of the unused-kind trim (B-3).
- The block size, from the measurement.
- The home of the live buffer counter.

## Tickets
- To file: "Mesh GPU cache: fewer triangles while moving, with a display setting" (technique 4).
- To file: "GPU memory budget: a hidden object gives way to a visible object" (B-2).
- To file: "GPU memory budget: count material textures, never evict them" (B-4).
- To file: "Point cloud: decompressed normals stay stale after touchAllStamps" (technique 7, follow-up).
- To file, only if measured slow: "GPU memory panel: 30,000 rows".
- To file, only if the share of skipped blocks is poor: "Mesh culling: sort triangles by space".
- Update #7 "Mesh GPU cache: meshes with hidden vertices still use the slow path": the picture rule R2.
- Update #9 "Mesh GPU cache: meshes with several materials or textures still use the slow path": R2, approach A.
- Update #19 "Spatial blocks with frustum culling for very large meshes": approach A; ranges, not separate buffers.
- Update #29 "Mesh GPU cache: no buffer eviction for hidden meshes": item 1 withdrawn; B-2 and B-3.
- Update #59 "Mesh GPU cache: measure scenes with many small meshes": the staged plan and the 10 ms gate.
- Update #63 "Mesh GPU cache: draw normals as lines on a cached mesh": the GPU draw through the cloud cache.
- Update #116 "GPU memory list: per-draw cost grows with the number of meshes": it is step 2 of this work.
- Each fork ticket names the upstream issues that it addresses.

## Open for the owner
- None now.
- One stop is possible: the first task of #9 measures textured pictures with the light off.
  - If the shader and `glBegin` differ there, the controller asks which look is the reference.

## Glossary
- **Cached path**: the mesh draws from its GPU cache (`ccMeshVertexCache`, `ccMeshIndexCache`); the fast path.
- **`glBegin` fallback**: the old per-triangle draw; the coverage reference and the path that stays.
- **Per-frame shader path**: the draw that uploads the mesh from RAM each frame; the RAM path of a plain mesh.
- **Family**: a `ccMesh` and its sub-meshes; one object in the budget.
- **Resident**: the object holds all the GPU buffers that its draws ask for.
- **All-or-none**: an object has all those buffers or none.
- **Eviction target**: a resident object that must release for a more important one.
- **Rank**: the place of an object in the priority list; smaller is more important.
- **Shown**: the object drew in the last paint of its view; a hidden object is not shown.
- **Order key**: what the budget compares to find the less important object: shown, focus, rank.
- **Kind**: one named GPU buffer of a cache (for example `IdxPosition`); the unit of build and release.
- **Unused kind**: a kind that no draw of its object asked for in the last paint; released only for room.
- **Pinned holder**: bytes that count in the budget and are never released for room; the textures.
- **Indexed / expanded layout**: one entry per vertex, or 3 entries per triangle; chosen by the display flags.
- **Draw sequence**: the ordered triangles that one draw sends; the base of runs, blocks and the stride.
- **Kept list**: the triangles that pass the filters (hidden SF values, hidden vertices).
- **Run**: a range of a sequence with one material; one draw call.
- **Block**: a fixed-size range of a sequence with one bounding box; the unit of culling.
- **Frustum culling**: skipping blocks whose box is out of the view.
- **View test**: the check of a box against the 4 side planes of the view, with a pixel margin.
- **Stride / N**: draw one triangle in N; N comes from the limit of the setting.
- **Moving frame**: a frame drawn while the camera moves (`cameraMoving`); the only frame that may be reduced.
- **Stamp**: the change counter of a source; a buffer or a table is stale when a stored stamp differs.
- **Split check**: the lit picture rule: coverage from `glBegin`, colours from the shader.
- **Batch**: several small meshes in one buffer set and one draw call.
- **Arena**: one large GL buffer that holds the ranges of many objects; accounting stays per object.
- **State group**: meshes that draw with the same program, material and GL state; the unit of a batch.
- **Gate**: a measured condition that decides whether a later stage is built.
- **Normal lines**: one line per point along its normal; the "Draw normals as lines" option of a cloud.
