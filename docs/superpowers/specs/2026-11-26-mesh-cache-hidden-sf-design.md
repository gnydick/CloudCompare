# Mesh GPU cache: scalar fields with hidden values — design (#11)

## Intent
- Ticket: #11 "Mesh GPU cache: scalar fields with hidden values still use the slow path".
- Parent: #3 "Slow frame rate on small meshes: keep mesh data on the GPU". Base spec: `docs/superpowers/specs/2026-11-25-mesh-vbo-cache-design.md`.
- Owner symptom (#3): the owner's scene `project.bin` draws at 1.4–3.9 fps on an RTX 4090.
- Measured cause (2026-11-26, temporary timer `CC_DIAG_DRAW_TIMING`):
  - "Merged mesh" (3,734,445 triangles) takes about 250 of 253 ms per frame on the `glBegin` path.
  - Its shown SF 'Density' has display range [9.82 .. 10.31] of [2.31 .. 10.31]; grey is off.
  - 167,276 vertices are hidden; 364,617 triangles touch one and are not drawn.
  - The only fallback reason that is set: `showSF && sfMayHaveHiddenValues`.

## Today
- Line numbers refer to `libs/qCC_db/src/ccGenericMesh.cpp` at branch `mesh-vbo-cache` HEAD e2093005.
- `evaluateDisplayFlags` sets `fallBackDisplay` when `glParams.showSF && sfMayHaveHiddenValues` (`:362`).
- `prepareCachedDraw` refuses every mesh with `fallBackDisplay` (`:493`).
- The `glBegin` path skips a triangle when `getValueColor` is null for any of its 3 vertices (`:1467`–`:1478`).
  - In entity picking it keeps that skip and drops the colors (`:318`, `:1480`–`:1486`).
- `getValueColor` is null when the value is NaN or outside the display range, and grey is off (`ccScalarField.h:206`–`:216`).
- The SF stamp is touched by every display-parameter setter, grey included (`ccScalarField.cpp:752`, base spec "Stamps and where they are touched").

## Goals
1. A mesh whose only fallback reason is `showSF && sfMayHaveHiddenValues` draws on the cached path.
2. The cached picture equals the `glBegin` picture in every pixel and channel, in normal draw and in entity picking, when the light is off.
   - With the light on, the `glBegin` path and the shader light pixels differently even when no value is hidden (measured 2026-11-26: 53,462 of 65,536 pixels differ with no hidden value; 0 with the light off).
   - Owner decision (2026-11-26, "Split check"): with the light on, the drawn pixels (coverage) equal the `glBegin` picture exactly, and the colours equal the shader picture of a mesh made of only the kept triangles.
   - Result: a lit mesh with hidden SF values changes from `glBegin` lighting to the shader lighting that other meshes use.
3. A change of display range, grey, color scale, SF values notice or displayed SF shows on the next frame.
4. A frame with no change does no per-triangle CPU work.

## Non-goals
- The other fallback reasons stay as they are: #7 (hidden vertices), #9 (several materials), and the LUT/VBO/shader failures.
- No change to the `glBegin` path or the per-frame shader path.
- No instant range-slider drag: each range change rebuilds on the CPU (owner chose approach A, 2026-11-26).
- The LOD control stays: other fallback reasons still use it (#11 item 4 is not reached).

## Anti-goals
- A hidden triangle that draws, or a visible triangle that does not.
- A stale filtered list after a range change.
- The per-frame shader path drawing hidden triangles when the cache fails.

## Approaches
- A (chosen, owner 2026-11-26 "go with A"): a filtered index buffer on the CPU, uploaded once per change.
  - Equal pixels by construction: the GPU draws the same triangle set as the `glBegin` path.
- B (rejected): a per-vertex hidden mark and a fragment `discard`. Edge pixels differ; GLSL 120 has no geometry stage.
- C (rejected): move hidden vertices out of view. GL edge cases; shared vertices of visible triangles break.

## Decisions
### Path choice
- Split the fallback test into two flags. (designer's call)
  - `fallBackDisplay` stays as today. Evaluation B and the per-frame shader path read it.
  - New `cacheRefused`: `fallBackDisplay` without the `showSF && sfMayHaveHiddenValues` term.
  - `prepareCachedDraw` step 2 reads `cacheRefused`.
- New flag `filterHiddenSF = glParams.showSF && sfMayHaveHiddenValues`, also in entity picking (`:318` keeps `showSF` there).
- A mesh that fails a later step of the cached path takes evaluation B, so the `glBegin` path, as today.

### Filtered index buffers
- Four new index kinds in `ccMeshBufferKind`, in the index cache: (designer's call)
  - `TrianglesIndexedSF`, `TrianglesExpandedSF`, `WireIndexedSF`, `WireExpandedSF`.
  - Same entry format as the unfiltered kind of the same layout; only kept triangles appear.
- A kept triangle: all 3 vertices have a non-null `getValueColor` of the displayed SF.
- `TrianglesExpandedSF` also serves a `ccMesh` in the expanded layout: entries `3t`, `3t+1`, `3t+2` per kept `t`.
  - The cached draw of a filtered `ccMesh` in the expanded layout uses `glDrawElements`, not `glDrawArrays`.
- Wire: 6 entries per kept triangle, as the unfiltered wire kind.
- A sub-mesh filters its own triangles; the hidden test reads the parent's cloud SF.
- The draw picks the SF kind when `filterHiddenSF`, else today's kind. Both may stay built; switching grey does not rebuild.

### Change detection
- Each SF kind depends on the stamps of its unfiltered kind, plus the SF stamp and the color scale stamp.
- The index cache reads the displayed SF and its scale at prepare time, as the vertex cache does (`ccMeshGLCache.cpp:374`–`:377`).
- A switch to another SF reads as a change: stamps are unique (base spec "Change detection").
- Limit, as the SF color buffer today: a value write with no `computeMinAndMax` or other notice stays stale.

### Fill
- Two passes. (designer's call)
  - Pass 1: one hidden bit per cloud vertex from `getValueColor`; parallel over vertex blocks.
  - Pass 2: per-block kept counts, a prefix sum, then a parallel write of the kept entries.
- The buffer size is the kept count. The entry order is the triangle order, as the `glBegin` path draws.
- The fill is read-only on sources; the base spec "Thread safety of the fill" applies.
- Zero kept triangles: no GL buffer, and the draw issues no call. It is still the cached path.

### Checks
- The largest index of a filtered buffer is at most that of its unfiltered kind. The existing range checks hold.
- The SF size check of the vertex cache (`CheckSources`, at least `cloud->size()` values) also guards pass 1.

## Tests
- `TestMeshDisplayFlags`: `cacheRefused` is false and `filterHiddenSF` true for an SF with hidden values and no other reason; `fallBackDisplay` stays true.
- GL offscreen, cached equals `glBegin`, pixel for pixel, for:
  - indexed layout, expanded layout (tri normals), sub-mesh in each layout, wireframe in each layout;
  - NaN values hidden; values below and above the display range hidden;
  - entity picking pass;
  - all triangles hidden (empty picture), no triangle hidden.
- Fresh picture on the next frame after: `setMinDisplayed`, `setMaxDisplayed`, `showNaNValuesInGrey(true/false)`, color scale change, switch of displayed SF.
- No rebuild on a frame with no change (rebuild counter, as the existing cache tests).
- Measure: the owner's scene before and after, same build config, alternate runs.

## Left to the builder
- Names of helpers and the block size of the fill.
- Where the hidden-bit pass lives, in `ccMeshBufferFill` next to the existing fills.

## Glossary
- `glBegin` path: the fallback draw; its triangle skip is the reference picture.
- cached path: the draw from per-mesh GPU buffers of the base spec.
- evaluation A / B: the two flag evaluations of the base spec "Path choice and LOD"; A has no LOD and feeds the cached path.
- stamp: the change counter of a source; a buffer is stale when a stored stamp differs.
- index kind: one index buffer type held by `ccMeshIndexCache`.
- prefix sum: running total of the kept counts; it gives each block its write offset.
