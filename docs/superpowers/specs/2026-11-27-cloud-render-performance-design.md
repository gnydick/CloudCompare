# Cloud render performance — design

## Intent
- Owner, 2026-11-27: "do what you think is right, focus on performance over 3dmouse."
- Scope: five tickets on point cloud drawing.
  - #73 "Auto-pick rotation center stalls each frame on a GPU depth read".
  - #67 "Point cloud draw: thousands of draw calls per frame for very large clouds".
  - #69 "Point cloud draw: no frustum culling of chunks".
  - #65 "Point cloud LOD passes re-send points from RAM every frame".
  - #71 "Point cloud VBO allocation failure falls back to a full client-array draw".
- This file gives the cause of each ticket, the chosen approach, the order of work, the tests and the measurement.
- Every claim has a label: "measured" (with its source) or "believed" (with what settles it).
- Every code reference uses the line numbers of `origin/master` at commit `a2a500c7`.

## Evidence
### Sources
- Trace: `build/profile/fps-1335.nsys-rep`; its export `build/profile/fps-1335.sqlite` (table `OPENGL_API`, 14,439,731 rows).
- Logs: `build/profile/cpu-1336.log` (2 s samples), `build/profile/gpu-1336.log` (`nvidia-smi`, 1 s samples).
- Scene: the owner's cloud, RTX 4090, Release build, 195.6 s of trace.
- A frame is the time from one `SwapBuffers` to the next (2,984 frames).
- Context 15 draws the 3D scene. Context 13 is the Qt composition (4 `glDrawArrays` per frame).
- Trace second `s` is about clock time 13:36:00 + `s` (session start 13:35:59, measured).

### Frame classes (measured)
- Full-draw frame: 6,329 `glDrawArrays` on context 15, after one `glClear`. Count: 2,267 frames, 89.3 s.
- LOD level-0 frame: 1 `glDrawArrays` after one `glClear`. Count: 53 frames. Median 91.8 ms.
- LOD refinement frame: 1 `glDrawArrays`, no `glClear`. Count: 336 frames. Median 54.0 ms.
- Frame with no cloud draw: 328 frames.
- Full-draw windows of about 10 s each (the "Test Frame Rate" runs), measured per window:
  - 56-65 s: 15.9 fps; frame 58.2 ms; blocked 51.7 ms; rest 5.5 ms.
  - 72-81 s: 7.1 fps; frame 154.0 ms; blocked 146.6 ms; rest 5.9 ms.
  - 94-103 s: 45.7 fps; frame 17.5 ms; blocked 12.7 ms; rest 4.8 ms.
  - 140-150 s: 23.4 fps; frame 38.7 ms; blocked 34.3 ms; rest 4.5 ms.
  - 156-166 s: 11.5 fps; frame 86.2 ms; blocked 80.5 ms; rest 5.4 ms.
  - 178-188 s: 35.0 fps; frame 25.2 ms; blocked 20.7 ms; rest 4.3 ms.
  - "Blocked" is the time in `glGetBufferSubData` plus `glMapBufferRange`. All values are medians.
- The 6,329 draw calls take 3.3 ms of CPU time per full-draw frame (median, first call to last call).
- Window 44-51 s: 74.6 fps; frame 5.6 ms; blocked 0.0 ms; the same 6,329 draw calls per frame.
  - GPU load in that window: 26 % to 82 % (`gpu-1336.log`).
  - Believed: this is the stride-decimated draw (`decimStep`, `libs/qCC_db/src/ccPointCloud.cpp:3636`), while the LOD structure is built.
  - What settles it: the `[LoD]` lines of the CloudCompare console for that run.

### The blocking read (measured, and what it means)
- Measured: `glGetBufferSubData` takes 41.98 s in 2,512 calls. `glMapBufferRange` takes 15.85 s in 150 calls (maximum 346.8 ms).
- Measured: in full-draw frames, these two calls take 57.8 s of 89.3 s (65 %).
- Measured: the two calls come only from the depth pick of the auto-pick function.
  - `QOpenGLBuffer::read` is `glGetBufferSubData` (Qt 6.11.2, `qopenglbuffer.cpp:354`).
  - `QOpenGLBuffer::map` is `glMapBufferRange` (Qt 6.11.2, `qopenglbuffer.cpp:560`).
  - Their only callers in `libs` and `qCC` on master are `ccGLWindowInterface.cpp:4231` and `:4254`.
  - In each sampled frame, the call is next to the `glReadPixels` of the pick (5 sampled windows, 2 frames each).
- Correction to #65: the `glMapBufferRange` stalls of 150-347 ms are the auto-pick read. They are not LOD uploads.
- Measured: the read blocks in the windows where the GPU is at full load.
  - Windows with a block: GPU load 93 % to 100 % (`gpu-1336.log`, 13:36:56-13:37:04, 13:37:36-42).
  - Window 44-51 s: the same read, the same 6,329 draws, GPU load 26 % to 82 %, median block 0.0 ms.
- Measured: the CPU needs about 5 ms per full-draw frame. The GPU needs 17 ms to 154 ms.
- Conclusion (believed): the read is where the CPU waits for a full GPU. It is not the cause of the frame time.
  - A read that does not block moves the wait to `SwapBuffers` or to the driver queue.
  - Expected frame-rate gain of #73 alone, in full-draw frames: about 0.
- What settles it: step 0 of the measurement (frame-rate test, auto-pick on and off, same view).

### The "second pass" (measured)
- The tickets say: 207 million points, 6,333 draws, so two passes over the cloud.
- Measured: there is one pass.
  - The 6,329 draws are one run on context 15: one FBO binding, one `glClear`, no call between them.
  - No GL filter pass, no stereo pass and no picking pass is in the frame.
  - 6,333 is 6,329 cloud draws plus the 4 draws of the Qt composition.
- Measured: the code draws each chunk of 65,536 points one time (`ccPointCloud.cpp:4188`-`:4222`; `ccHObject.cpp:775`).
- Measured: GPU memory grows by 6,423 MiB when the cloud loads (`gpu-1336.log`: 6,669 MiB at 13:36:32, 13,092 MiB at 13:36:36).
  - 6,329 chunks hold between 414,711,809 and 414,777,344 points.
  - 414.7 million points × 16 bytes (position and color) = 6,328 MiB. This agrees.
  - 207 million points need 32.5 bytes per point for 6,423 MiB. No VBO layout has that size (`ccPointCloud.cpp:99`-`:189`: at most 20 bytes).
- Measured: each LOD frame has exactly 1 cloud draw (389 frames). Two clouds give 2 draws.
- Conclusion (believed): the scene holds one cloud of about 414.7 million points. The value 207 million in the tickets is wrong.
- What settles it: the point count in the Properties panel of the cloud.
- Decision: there is no waste to remove here. No new ticket. The ticket texts need the corrected count.

### LOD frames (measured)
- LOD level-0 frame: 89.0 ms pass before the first draw call (median). The GPU load is 3 %.
- LOD refinement frame: 51.2 ms pass before the first draw call (median).
- The main thread uses 100 % of one core in these windows (`cpu-1336.log`, 13:37:24-13:37:32).
- Believed: the 51 ms are the index map, the copy of 1 million points from RAM, and the upload.
- Believed: the other 38 ms of a level-0 frame are the visibility reset and the visibility test.
- What settles it: the timers of "Counters and switches" (the trace has no CPU samples).
- Measured: the first full draw after LOD frames stalls 1.0 s to 1.2 s before its first draw call (trace 94.6 s and 117.8 s).
  - Cause (code): an LOD frame releases all VBOs (`ccPointCloud.cpp:3568`-`:3574`). The next full draw uploads the cloud again.
  - `cpu-1336.log` agrees: the process memory falls by about 5 GB in each LOD window.

### Not measured
- The trace does not record `glBufferData` or `glBufferSubData`. Upload sizes come from the code only.
- The trace has no CPU samples. No CPU split inside a frame is measured.
- The views of the frame-rate tests are not known. The share of points outside the view is not known.
- The spatial order of the points in the file is not known.

## Today (code)
- Files: `libs/qCC_db/src/ccPointCloud.cpp` ("cloud file"), `libs/qCC_glWindow/src/ccGLWindowInterface.cpp` ("window file").
- Auto-pick (window file):
  - The option is on by default (`:334`).
  - `draw3D` calls `getClick3DPos` at the screen center after the entities, in every 3D pass (`:5174`-`:5183`).
  - `getGLDepth` (`:4176`) binds the main FBO (`:4214`-`:4218`).
  - Less than 100 ms after the last read: it reads the PBO of the previous frame with `read` (`:4228`-`:4231`).
  - Then it starts a new `glReadPixels` into the PBO (`:4247`).
  - 100 ms or more after the last read: it maps the PBO and waits for the frame it just sent (`:4251`-`:4258`).
  - `doPaintGL` uses the result only when the mouse does not move and the LOD cycle is done (`:4934`-`:4951`).
  - `setPivotPoint` starts no redraw (`:1445`-`:1484`).
  - Stereo mode does not use the PBO (`:5178`).
- Cloud VBOs (cloud file):
  - One `VBO` object per chunk of 65,536 points (`libs/qCC_db/include/ccChunk.h:27`-`:28`; cloud file `:81`-`:198`).
  - Each chunk has up to 3 GL buffers: positions, colors, normal indexes.
  - `updateVBOs` builds all chunks in one call (`:6039`-`:6298`).
  - A failure at chunk 0 sets the state `FAILED` for the cloud (`:6258`-`:6273`). A failure at a later chunk stops the loop.
  - `FAILED` never clears until `releaseVBOs` (`:6047`, `:6305`).
- Cloud draw (`drawMeOnly`, cloud file `:3477`):
  - It builds a GLSL display program (`:3729`-`:3819`).
  - Full draw: one loop turn per chunk, with a bind and a pointer call per attribute, then `glDrawArrays` (`:4186`-`:4247`).
  - A chunk with no VBO goes through the stream buffers: one upload per chunk per frame (`:2931`-`:2945`, `:3110`-`:3124`).
  - With the program, the SF values always go through the stream buffer: one upload per chunk per frame (`:3168`-`:3177`).
  - With the program and a SF, `updateVBOs` allocates a color buffer and writes nothing into it (`:6137`, `:6179`).
  - A cloud with a color override gets no VBO (`:6041`-`:6045`). All its positions go through the stream buffer.
  - No test against the view frustum exists in the full draw.
- LOD (cloud file and `libs/qCC_db/src/ccPointCloudLOD.cpp`, "LOD file"):
  - LOD is active only with "decimate cloud on move", above `minLODPointCount` (`:3549`-`:3552`).
  - LOD is not active during the frame-rate test, nor in stereo mode (window file `:5063`-`:5065`).
  - Level 0 resets and tests the visibility of the LOD cells (cloud file `:3601`; LOD file `:513`-`:530`, `:575`-`:673`).
  - The reset writes every cell of every level (LOD file `:522`-`:529`).
  - Each pass asks for an index map of at most 1,048,576 points (cloud file `:2888`, `:3606`-`:3607`; LOD file `:750`).
  - The pass copies each attribute, point by point through the index map, into static CPU arrays (`:2893`-`:2896`, `:3206`-`:3434`).
  - It uploads the arrays to the stream buffers and draws (`:4120`-`:4185`).
  - "VBOs are not compatible with LoD" (`:4065`). An LOD frame releases the VBOs (`:3568`-`:3574`).
  - While the LOD structure is built, the cloud draws every `decimStep`-th point of each chunk (`:3636`-`:3650`).
  - The window starts the next refinement pass at most every 50 ms (window file `:4980`-`:4987`).
- Frame-rate test (window file `:4749`-`:4836`): it rotates the view for 10 s. LOD is off during the test (`:5064`).
- Shared parts from the mesh cache, on master:
  - `ccChangeStamp` (`libs/qCC_db/include/ccChangeStamp.h`). The cloud has three stamps (`libs/qCC_db/include/ccPointCloud.h:168`-`:185`).
  - `ccGLBufferSlot` (`libs/qCC_db/include/ccGLBufferSlot.h`): one cached GL buffer, sized with `glBufferData`.
  - `ccParallel::ForBlocks` (`libs/qCC_db/include/ccParallelBlocks.h:48`).
  - `ccMeshBufferFill::FillVertexNormalIndexes` with no parent: one entry per cloud point (`ccMeshBufferFill.h:64`).
  - `ccMeshCacheFailureState`: a failed mark with stamp values (`ccMeshGLCache.h:95`).
  - `ccReleaseMeshGLCaches` and the "Refresh GPU cache" menu item (`ccMeshGLCacheRelease.h:31`).
  - Offscreen GL tests: `libs/qCC_db/test/GLTestHarness.h`, `StubDisplay.h`.

## Goals
1. An LOD pass copies no point data on the CPU and uploads no point data (#65).
2. An LOD frame does not release the GPU buffers of the cloud. A full draw after LOD frames uploads nothing (#65).
3. A full draw of a cloud issues a number of GL draw calls that does not grow with the point count (#67).
4. A full draw does not send the blocks that are fully outside the view frustum (#69).
5. No paint waits in a GL read for the auto-pick (#73).
6. A cloud that does not fit in GPU memory draws a bounded number of points per frame from RAM (#71).
7. The picture stays the same. Each exception is in "Picture-equality rule".
8. Each gain has a number from the same build, with the change on and off.

## Non-goals
- No change to the LOD algorithm: the cells, the visibility test and the index map stay.
- No change to the points that an LOD pass draws, nor to the pass size of 1,048,576 points.
- No change to the 50 ms pace of the refinement passes.
- No change to the `glBegin` fallback paths (`:3832`-`:4059`).
- No change to stereo mode. Its pick stays a synchronous `glReadPixels`.
- No change to the mesh cache.
- No newer graphics API, no VAO, no render thread, no new dependency.
- No tuning for Intel or AMD GPUs (#31 covers them later).

## Anti-goals
- A frame that shows old data after a change.
- A frame rate lower than today in any of the measured cases.
- More GPU memory than today for a cloud in a full draw.
- A GL call on a thread that is not the GUI thread.
- A second copy of code that exists in the mesh cache.

## Constraints
- OpenGL functions: `QOpenGLFunctions_2_1`, compatibility profile. GLSL `#version 120`. No VAO.
- All GL calls stay on the GUI thread.
- No new dependency. OpenMP is the only thread tool for fills, as in the mesh cache.
- Test GPU: Windows, RTX 4090. No other GPU is tested in this work.
- Generic code goes to a shared home in `qCC_db`, never inside `ccPointCloud` (owner rule).
- `ccGLBufferSlot` holds at most 2,147,483,647 entries (`ccGLBufferSlot.h:52`).
- Contexts are shared between 3D views. Buffers are shared. The slot checks the share group.
- Branch: new branch from `origin/master`. Branch `navlib-3d-mouse` changes `getGLDepth` too (see "Merge with navlib-3d-mouse").

## Approaches
### #65 — LOD passes
1. Draw the pass with an index list into GPU buffers that hold the whole cloud. **Chosen.**
   - The CPU copies no point. Only the index list goes to the driver (4 bytes per point).
   - The points and their order stay the same, so the picture is the same.
   - It needs buffers that one index space can address (see #67).
   - The index map and the visibility walk stay on the CPU.
2. Store the points in octree order and draw ranges with `glMultiDrawArrays`.
   - Rejected: level 0 takes about 1 point per cell. The ranges have 1 point each.
3. A fixed point subset per level, kept on the GPU.
   - Rejected: it changes the picture of each level. The ticket forbids this.
4. Draw level 0 as a stride-decimated draw of the GPU buffers while the camera moves.
   - Measured: 5.6 ms per frame for this kind of draw (window 44-51 s).
   - It changes the picture of level 0.
   - **Chosen as well, for level 0 of a cached cloud** (owner, 2026-11-27: "B but it should be a configurable threshold").
   - Threshold: a display setting "Points drawn while moving", the most points one moving frame draws. (my reading of "threshold"; the owner can correct it)
     - The stride is `ceil(cloud size / threshold)`.
     - Default: chosen by measurement in step 2, the largest round count that keeps the moving frame at or below 10 ms on the owner's scene.
   - Approach 1 still serves the refinement passes and clouds not on the cached path.

### #67 — draw calls
1. One GL buffer per attribute for the whole cloud. **Chosen.**
   - One bind and one pointer call per attribute per frame. One draw call for the cloud.
   - One index space for the LOD passes.
   - Risk: a buffer above 4 GiB. Believed to work on the test GPU; the large-buffer test settles it.
2. Large blocks of some million points each.
   - More robust allocation.
   - Rejected: an LOD pass must then sort its indexes by block. The draw order changes, and the picture with it.
3. Keep the 65,536-point VBOs and use `glMultiDrawArrays`.
   - Rejected: one multi-draw call needs one buffer binding.

### #69 — frustum culling
1. One bounding box per block of 65,536 points in cloud order; skip the blocks outside the frustum. **Chosen.**
   - The draw order of the other points stays. A skipped block draws no pixel today.
   - The gain depends on how compact the blocks are. This is not measured.
2. Use the LOD cells for the cull.
   - Rejected: the cells are in octree order. The draw order changes.
3. Sort the points in space at load time.
   - Rejected for now: it changes point indexes. Follow-up ticket if approach 1 culls too little.

### #73 — auto-pick read
1. Start the read in one frame and take the result when a completion marker says it is ready. **Chosen.**
   - No GL call of the paint waits for the GPU.
   - The marker is a GL query (GL 1.5, in `QOpenGLFunctions_2_1`).
2. A ring of 2 or 3 PBOs, read 2 frames later.
   - Rejected: with a full GPU the older frame is not always done. The read blocks again.
3. `glFenceSync` with `glClientWaitSync`.
   - Rejected: not in the 2.1 function set. It is the better tool when #31 raises the function set.
4. Pick only when the camera is still, with a blocking read.
   - Rejected: the GUI thread then waits up to 347 ms after each stop (measured maximum of the map call).

### #71 — GPU memory
1. A byte budget, tested before each build; a cloud that does not fit draws through bounded RAM paths. **Chosen.**
2. Keep a part of the cloud on the GPU ("upload what fits") and send the rest from RAM.
   - Rejected: an LOD pass needs every point on the GPU. A part serves no LOD pass.
   - This differs from the text of #71. The owner must confirm (open question 3).

## Decisions
- 2026-11-27, owner: performance first; the designer chooses.
- Every other decision below is marked "(designer's call)".

### Order of work
- The order is by expected gain per effort. (designer's call)
- Step 0 — baseline, no code: the owner runs "Measurement", parts A and B. It settles the gain of #73.
- Step 1 — cloud GPU cache and full draw from it (#67).
  - Gain alone: 3.3 ms of CPU per full-draw frame (measured cost). No frame-rate gain in GPU-bound frames (believed).
  - It is first because steps 2, 3 and 5 need it.
- Step 2 — LOD passes from the cache (#65).
  - Gain: the copy and upload part of 51 ms per pass (believed: more than half).
  - Gain: no stall of 1.0-1.2 s when a full draw follows LOD frames (measured cost).
  - This is the largest measured loss with an idle GPU.
- Step 3 — frustum culling of blocks (#69).
  - Gain: GPU time in proportion to the culled share. Zero when the whole cloud is in view.
  - Its first task measures the culled share on the owner's cloud.
- Step 4 — auto-pick read with no wait (#73).
  - Gain: about 0 fps in full-draw frames (believed). No stall in a GL read (57.8 s of the trace).
  - It shares no file with steps 1 to 3. It can run at the same time as step 1.
  - Rule: if step 0 shows 10 % or more frame rate with auto-pick off, step 4 becomes step 1.
  - **Step 0 result (owner, 2026-11-27, frame-rate test, same view, today's build):** auto-pick on 24 fps; off 32.5 fps (+35 %).
    - The rule applies: #73 is now the first step. The belief "about 0 fps" above was wrong.
- Step 5 — GPU memory budget (#71).
  - Gain on the owner's scene: none (the cloud fits). It prevents the slow path on small GPUs.
- Tickets that share one change: #67, #65, #69 and #71 all use the cloud GPU cache of step 1.
- #73 is a separate change in `qCC_glWindow`.

### Cloud GPU cache (steps 1, 2, 3, 5)
- One cache object per `ccPointCloud`. (designer's call)
- It holds one `ccGLBufferSlot` per attribute kind. Each buffer has one entry per point, in cloud order.
  - Position: 3 × `PointCoordinateType`. Depends on the points stamp. Direct upload of the point array.
  - RGBA: 4 × `GL_UNSIGNED_BYTE`. Depends on the colors stamp. Direct upload of the color array.
  - SF value: 1 × `GL_FLOAT`. Depends on the stamp of the displayed SF. Direct upload of the SF data, as `:3173` sends it.
  - Normal index: 1 × `GL_FLOAT`. Depends on the normals stamp. Parallel fill with `FillVertexNormalIndexes`.
- A `static_assert` on the element size guards each direct upload.
- Each buffer is built by the first draw that needs it, and again when its stamp or the point count differs.
- A draw asks only for the kinds that it shows. A cloud that shows a SF holds no color buffer.
- A size check comes before each build: the color table, the normals table and the SF hold one entry per point.
  - A failed check sends the cloud to the old path for that frame, with one warning per stamp value.
- An allocation failure sets a failed mark with the stamp values, releases every buffer of the cloud, and logs one warning.
  - The mark clears when a stamp value differs, and on a release.
  - The mark and the warning memory use the mesh type, moved to a generic name in the shared home. (designer's call)
- Release: the destructor, `setDisplay`, `removeFromDisplay`, and the "Refresh GPU cache" menu item.
  - The walk of `ccReleaseMeshGLCaches` also releases cloud caches. One function does both.
- The cache frees GL buffers only through `ccGLBufferSlot`. No destructor needs a current context.
- The cache and the old `vboSet` never hold buffers for the same cloud at the same time.
  - A cloud that enters the cached path calls `releaseVBOs` first. A cloud that leaves it releases the cache.
- The fills and the bounds scan reuse `ccParallel::ForBlocks`. No new loop helper.
- Limit that stays: an edit in place with no notice leaves a stale buffer, as today.

### Path choice
- A cloud draws on the cached path when all of these are true: (designer's call)
  - the cache switch is on;
  - `context.useVBOs` is true;
  - the display program exists (`:3822`);
  - the cloud has no visibility table (`:3717`);
  - the point count is at most `ccGLBufferSlot::MaxEntryCount`;
  - the failed mark is clear and the size check passes;
  - the budget of step 5 accepts the buffers.
- Every other cloud draws on today's path, with no change. This is "the old path".
- The old path stays in the code. It is the reference picture for the tests.
- The test runs before any GL state change of the frame. No exit from the cached path exists after it.
- A cloud with a color override is a candidate. It needs the position buffer only.
- Entity picking uses the cached path with the same flags as today (`:3524`-`:3543`).

### Full draw and decimated draw (step 1)
- Full draw: bind each needed buffer once, set its pointer once, then draw the point ranges.
  - Without culling: one `glDrawArrays(GL_POINTS, 0, count)`.
  - With culling: one `glMultiDrawArrays` with the visible ranges.
- Decimated draw (`decimStep` above 1): one draw per block of 65,536 points, with a pointer offset per block. (designer's call)
  - It draws the same points as `:4190`-`:4222`: every `decimStep`-th point from the start of each block.
  - Its call count stays as today. It runs only while the LOD structure is built.
- The program, the uniforms, the textures and the GL state stay as in `:4073`-`:4105`.
- After the draw, the `GL_ARRAY_BUFFER` binding is 0 and every attribute array is disabled.
- Result for a SF: no upload per frame, and no unused color buffer.

### LOD passes (step 2)
- An LOD pass of a cached cloud draws with `glDrawElements(GL_POINTS, count, GL_UNSIGNED_INT, ...)`.
- The index list is the index map of the pass, in the same order (`:4128`).
- The attribute buffers are the cache buffers, with stride 0.
- The pass builds the stale buffers first, as a full draw does.
- An LOD frame of a cached cloud does not call `releaseVBOs` (`:3573` stays for the old path only).
- The LOD pass uses the cache only when the cache entry count equals the cloud size. (designer's call)
- A cloud that is not on the cached path keeps today's LOD pass.
- Effect on memory: a cached cloud keeps its GPU buffers in LOD mode. Today it holds none in LOD mode.
  - On the owner's scene this is about 6.3 GiB of 24 GiB (measured growth of GPU memory with today's VBOs).
  - The budget of step 5 limits it.
- The first LOD frame of a cloud uploads the cloud once (about 1 s on the owner's scene, measured for today's upload).
- First task of step 2: measure the CPU split of an LOD pass with the timers.
  - Rule: if the copy and the upload are less than half of the pass, stop and report before more work. (designer's call)
- The visibility reset, the visibility test and the index map stay as they are. Their cost has a follow-up ticket.
- Result of the first task (owner, 2026-11-28, build d2f00744): copy + upload = 4.2 ms of a 49.2 ms moving frame. The rule stopped the work.
- Owner decision, 2026-11-28, verbatim: "agree, skip 9 and do 10". The cached LOD pass above (Task 9) moves to #100.
- Without Task 9, an LOD pass stays on the old path, and it keeps the cache buffers. (controller's call, shown to the owner on 2026-11-28)
  - Today the old path drops the cache buffers. Each stop of the camera then drops the cache, and the next motion uploads it again (about 1 s).
  - The memory effect is the one above: the cache stays in GPU memory in LOD mode, and the budget of step 5 limits it.
  - The cache and the VBOs of the cloud still never hold buffers at the same time: an LOD pass builds no VBOs.
  - Test: after a still LOD pass, the next moving frame builds no buffer (`buildsPosition == 0`).

### Frustum culling (step 3)
- A block is a range of 65,536 points in cloud order (`ccChunk::SIZE`). The last block can be shorter.
- Each block has one axis-aligned bounding box (6 floats).
- The boxes are computed once per value of the points stamp, with `ccParallel::ForBlocks`. (designer's call)
  - The scan runs in the frame that builds the position buffer.
  - The box table and its scan are generic. They go to the shared home.
- Each full draw and each decimated draw tests each box against the view.
  - The test uses the matrices that GL holds at the draw, as `:3594`-`:3596` reads them. They include the GL transformation of the entity.
  - The test is in clip space, on the 8 corners of the box. (designer's call)
  - A block is skipped only when all 8 corners are outside the same clip plane.
  - The left, right, bottom and top planes get a margin of half the point size in pixels. (designer's call)
  - Reason: a wide point with its center outside can still cover pixels on some drivers (believed; the edge test settles it).
  - The clip planes of the entity and the near and far clip distances are not used. This is the safe side.
- Adjacent visible blocks merge into one range.
- The LOD passes do not use the boxes. The LOD cells have their own test.
- First task of step 3: log the share of skipped blocks on the owner's cloud, at three zoom levels.
  - Rule: if the share is below 20 % in the closest view, stop and file the spatial-order ticket. (designer's call)

### Auto-pick read (step 4)
- A pick request is: one `glReadPixels` of the center pixel into the PBO, one marker, and the camera of that 3D pass.
- The request starts at the place of today's call (`:5174`), before the pivot symbol is drawn.
- A frame starts a request when all of these are true: (designer's call)
  - auto-pick is on and the view is not in stereo mode;
  - no request is pending;
  - the mouse does not move the view (`m_mouseMoved` is false). Today's result is discarded in that case (`:4935`).
- The marker is a GL query that begins and ends directly after the `glReadPixels`. (designer's call)
  - `GL_QUERY_RESULT_AVAILABLE` tells that the GPU passed the marker. The PBO then holds the depth.
- Each paint tests the marker of a pending request first. It never waits.
- When no paint comes, a single-shot timer on the GUI thread tests the marker until the request is done.
- When the marker is ready:
  - read the PBO (the data is ready, so the read does not wait for the GPU);
  - unproject with the camera of the request, not with the live camera;
  - call `setPivotPoint(P, true, false)` when today's conditions hold (`:4934`-`:4937`).
- A depth of 1.0 gives no pivot change, as today (`:4305`).
- After a result, the next 3D paint with another camera starts a new request. A still view ends with the point of its last frame.
- The synchronous map (`:4251`-`:4258`) and the 100 ms rule (`:4228`) go away.
- No PBO support, or stereo mode: today's synchronous `glReadPixels`, with no change.
- A resize, an FBO change and a release of the GL state cancel a pending request.
- `getGLDepth` keeps its synchronous path for its other callers (`:6496`, `:6564`).
- Picture: the same. Pivot: the same point as today for a still view, at most a few frames later.
  - While the view turns in the frame-rate test, the pivot is the center point of an earlier frame. Today it mixes two frames.

### GPU memory budget (step 5)
- One budget for the process, in bytes, for all cloud cache buffers. (designer's call)
- The budget class is generic (reserve, release, total). It goes to the shared home. The mesh cache can join it later.
- Default value: half of the dedicated video memory when the driver reports it; else 2 GiB. (designer's call)
- The budget is a display setting the user can change (owner, 2026-11-27: "Make it configurable").
  - The setting holds a byte value; "automatic" keeps the default above.
  - A change applies at the next frame; clouds above the new budget release their buffers.
  - Source: `GL_NVX_gpu_memory_info` or `GL_ATI_meminfo`, read with `glGetIntegerv`. No new dependency.
- A cloud reserves the bytes of its needed kinds before a build. A refused reserve builds nothing.
- A refused reserve and a GL allocation failure give the same state: "not resident", with the failed mark.
- A cloud is resident with all its points or with none. (designer's call; owner accepted 2026-11-27)
- A cloud that is not resident never streams all its points in one frame, except for entity picking.
  - LOD structure ready: every frame is an LOD pass through the stream buffers, also when the camera is still.
    - This holds also when "decimate cloud on move" is off, and in the frame-rate test. (designer's call)
  - LOD structure not ready: one decimated pass. The CPU copies every `d`-th point and uploads only those.
    - `d` keeps the pass at or below 4 × 1,048,576 points. (designer's call)
  - Entity picking: one full pass through the stream buffers. It runs once per click.
- The old `FAILED` state follows the same rule: no full stream draw for a cloud above `minLODPointCount`.
- One log line per cloud per mark: the cloud name, the bytes asked, the budget and the bytes in use.
- Picture: a cloud that is not resident shows fewer points while it moves or loads. #71 permits this.

### Counters and switches
- One statistics record per paint. The draw context holds a pointer to it; a null pointer means off. (designer's call)
- The record is a value of that paint. It is not a running total.
- Fields, each with its denominator:
  - cloud draw calls; points sent;
  - blocks drawn and blocks in total;
  - bytes uploaded: buffer builds, stream uploads and index lists, each apart;
  - buffer builds per kind;
  - pick requests started; pick reads done while the marker was not ready (must be 0); synchronous pick reads;
  - LOD pass times from the program's own clock: reset, visibility test, index map, copy, upload, draw calls.
- One diagnostic switch prints the record. It is off by default. It prints explicit zeros.
- The tests read the record through the same pointer. The instrument and the change are in the same build.
- One switch per change, each on by default: cache, LOD from cache, culling, asynchronous pick. (designer's call)
  - A switch that is off gives today's behavior for its change.
  - The owner sets them at start-up, without a new build. Tests set them in code.
- The cloud cache switch follows the form of `ccGenericMesh::SetGLCacheEnabled` (`libs/qCC_db/include/ccGenericMesh.h:389`).

### Merge with navlib-3d-mouse
- That branch adds a `DepthSourceBinding` class in the window file. `getGLDepth` uses it in place of `:4214`-`:4218` and `:4278`-`:4281`.
- That branch adds `getNearestGLDepth` and `hitTestPaintedFrame`. Both read the main FBO depth with a synchronous `glReadPixels`.
- That branch adds `recordPaintedCamera` after the entities in `draw3D`, directly before the auto-pick call.
- That branch makes the pivot symbol, the cross and the light star write no depth.
- Rules for a clean merge:
  - Step 4 does not touch the FBO bind and restore lines of `getGLDepth`. It changes only the PBO branch (`:4205`-`:4212`, `:4220`-`:4277`).
  - The pick request is a new function. It binds the depth source with its own small scope, so `DepthSourceBinding` can replace it in one place.
  - The request takes its camera from the matrices of `draw3D` (`:5081`-`:5110`). After the merge it can read the painted camera.
  - Step 4 does not change `getNearestGLDepth`. A hit test stays synchronous: it runs on demand, not per frame.
  - The hit test reads depth while a pick request is pending. The two use different targets (client memory and the PBO). No conflict.
- Tests: that branch adds `libs/qCC_glWindow/test/` with a window fixture (`TestWindowHit.cpp`).
  - Step 4 adds its window test in the same directory. The branch that merges second joins the two `CMakeLists.txt` files.
- Steps 1, 2, 3 and 5 change `libs/qCC_db`. The branch changes only the CMake lists there.
- Those steps touch the window file in one place: they attach and print the statistics record.

## Picture-equality rule
- Rule: with a change on and off, the two images are equal in every pixel and channel.
  - Both paths send the same points in the same order through the same program on the same driver.
  - A tolerance needs a measured reason, written in the plan.
- #67: full draw, decimated draw and entity picking follow the rule against the old path.
- #65: each LOD pass follows the rule against today's LOD pass, for the same index map.
- #69: the rule holds with culling on and off, also with a point size of 10 at the frustum edge.
- #73: the picture follows the rule. The pivot is equal for a still view after the request ends.
- #71: the rule does not hold for a cloud that is not resident. The ticket says so. A resident cloud follows the rule.
- Draw order is part of the rule: two points at the same depth give the color of the first one.

## Tests
- Framework: Qt Test, as in `libs/qCC_db/test`. GL tests use `GLTestHarness` and `CC_GL_SKIP`.
- View rule for every GL test and every measurement (owner, 2026-11-27: "any tests need to make sure that the objects in the scene are centered on the view pivot point and zoomed out enough to hold the objects"):
  - The pivot is the centre of the bounding box of the displayed objects.
  - The camera is zoomed out until every object is fully in view (the "Global zoom" view).
  - A test that needs a partial view (culling, zoomed-in) starts from this view and zooms in toward the pivot. The pivot stays at the centre.
  - The test checks both conditions before it measures or compares, and fails if either does not hold.
- The work is not done until one run on Windows reports the GL tests with zero skipped (`CC_TEST_REQUIRE_GL=1`).
- Unit, no GL: the block boxes of a cloud contain every point of their block; a serial and a parallel scan are equal.
- Unit, no GL: the frustum test never skips a box that holds a point inside the view (random boxes and views).
- Unit, no GL: the range merge gives the same point set as the list of visible blocks.
- Unit, no GL: the budget refuses a reserve above the limit and returns bytes on release.
- Unit, no GL: a short color table, a short normals table and a short SF each fail the size check.
- GL, #67: the cached path renders the same image as the old path.
  - Modes: no color, RGB, SF, SF with hidden values, normals with light, color override, entity picking, point size, clip plane, GL transformation.
  - Sizes: 1 point; 65,536 points; 65,537 points; 300,000 points.
- GL, #67: a full draw of 300,000 points issues 1 cloud draw call. The old path issues 5.
- GL, #67: a second draw with no change uploads 0 bytes, in each mode. This includes the SF mode.
- GL, #67: a cloud that shows a SF builds no color buffer.
- GL, #67: each change builds only its buffer: points, colors, normals, SF, another displayed SF, a size change.
- GL, #67: the decimated draw renders the same image as the old path, for `decimStep` 2, 3 and 170.
- GL, #67: `setDisplay`, `removeFromDisplay` and the refresh function release the buffers. The next draw builds them.
- GL, #67: a draw in a second share group releases and builds the buffers again.
- GL, #67: a cloud with built buffers is deleted with no current context, and after its context is destroyed. No crash.
- GL, #67: an injected allocation failure (`ccGLBufferTestHooks`) sets the mark, logs one warning, and draws through the old path.
- GL, #67: the array buffer binding is 0 after a draw and after each failure.
- GL, #67, large: a position buffer above 4 GiB uploads, and a draw of its last block gives the expected image.
  - This test is opt-in (an environment variable): it needs 5 GiB of RAM and of video memory.
  - Hole: no continuous check runs it. It must pass once on the test GPU before step 1 is done.
- GL, #65: an LOD pass from the cache renders the same image as today's pass, for level 0 and for 3 refinement passes.
- GL, #65: an LOD pass from the cache uploads only index bytes: 4 bytes per drawn point.
- GL, #65: LOD frames, then a full draw: 0 buffer builds and 0 point bytes in the full draw.
- GL, #65: a cloud with a visibility table uses today's LOD pass.
- GL, #69: a view that sees a part of the cloud draws fewer blocks than the total, and the image equals the image with culling off.
- GL, #69: a view that sees no point draws 0 blocks. A view that sees all points draws all blocks.
- GL, #69: points of size 10 at each edge of the view give equal images with culling on and off.
- GL, #69: the same with an entity GL transformation, and with a perspective view.
- GL, #69: a change of the points gives new boxes. No other change does.
- GL, #73 (window fixture): with auto-pick on, 20 paints give 0 reads with the marker not ready and 0 synchronous reads.
- GL, #73: after the view stops, the pivot equals the pivot that the synchronous path gives for the same frame.
- GL, #73: a paint with `m_mouseMoved` true starts no request.
- GL, #73: a resize with a pending request gives no pivot change and no GL error.
- GL, #73: stereo mode gives the same pivot as today.
- GL, #73: an empty center pixel gives no pivot change.
- GL, #71: a budget below the size of the cloud gives the mark and one log line. No buffer is built.
- GL, #71: that cloud, with a ready LOD structure, sends at most 1,048,576 points per frame, also with the camera still.
- GL, #71: that cloud, with no LOD structure, sends at most 4,194,304 points per frame.
- GL, #71: a second cloud that fits in the rest of the budget is resident and follows the picture rule.
- GL, #71: a release of the first cloud lets a refused cloud build on its next draw.
- Each counter test reads the statistics record of its own paint.

## Measurement
- The owner runs it. One build, Release, same scene, same window size, no other load on the machine.
- State with each number: the build, the switch values, the view, the point size, and the display mode (RGB or SF).
- Change one switch at a time. Run each case 3 times, in alternate order. Report every run.
- Standard frame-rate view (owner, 2026-11-27: "that will be the standard way to test frame rate. i'll zoom and center then put the pivot point in the top left corner of the viewport"):
  - Select the object, "Zoom and center" (pivot = bounding-box centre, object fits the view).
  - Then move the view so the pivot is in the top-left corner of the viewport.
  - Auto-pick must be off for this view: auto-pick on moves the pivot to the screen centre at the next frame.
  - So #73 (auto-pick) A/B runs use the old/new read switch (`CC_ASYNC_AUTOPICK=0` vs default) with auto-pick on, from the same start view.
- Step 0 runs on today's build. Each later step repeats the parts that it changes, with its switch on and off.

- Part A — full draw (Display > "Test Frame Rate"). The test turns LOD off by itself (`:5064`).
  - View 1: "Global zoom" (View toolbar), so the pivot is the scene centre and every object is in view.
  - View 2: from view 1, zoom in toward the pivot until about a quarter of the cloud is in view. Do not pan.
  - Case A1: auto-pick on. Case A2: auto-pick off (View toolbar, "Auto-pick rotation center").
  - Record: the "Framerate" line of the console, for each view and case.
  - Step 0 reads A1 against A2. Equal values confirm that the read is only the place of the wait.
  - Step 1 adds: cache switch on and off. Step 3 adds: culling switch on and off, in view 2.
- Part B — LOD while moving, through the new "LOD frame-rate test" (Display menu), not by hand.
  - Owner, 2026-11-27: "we're not sure if lod is slow. it should really be tested with the object taking lod into effect, but if you run the fps test it will cancel if you interact with the program".
  - So the claim "LOD passes are slow" is not settled. The trace frames came from mouse use with LOD on by accident (uncontrolled).
  - The LOD test turns the view by itself, as the frame-rate test does, but keeps LOD on. No mouse input is needed.
  - Phase 1, moving: 10 s of turning; each frame is drawn as a moving frame (level 0).
  - Phase 2, still: the view stops; the test waits until the LOD cycle draws the full picture.
  - Console lines: median and 90th-percentile frame time of phase 1; phase 2 time to the full picture and its pass count.
  - It starts only when the LOD structure of every displayed cloud is ready; else it says so and does not start.
  - It obeys the view rule (pivot at the scene centre, every object in view) and checks it before it starts.
  - Manual turning stays as a check only:   - Display settings: "When moved, decimate clouds over" on ("decimate cloud on move" in this file).
  - Wait until the console says the LOD structure is ready.
  - Turn the view with the mouse for 10 s, at a steady speed. Then release and wait 10 s.
  - Record with the diagnostic switch on: median frame time of the level-0 frames and of the refinement frames.
  - Record: the LOD pass times (reset, visibility test, index map, copy, upload).
  - Step 0 needs an Nsight run for this part: today's build has no diagnostic line.
  - Step 2 adds: LOD-from-cache switch on and off.
- Part C — LOD off while moving: "decimate cloud on move" off; turn the view for 10 s in view 1 and in view 2.
  - Record: median frame time, with auto-pick on and off.
- Part D — LOD, then full draw: turn the view with LOD on, release, then start the frame-rate test at once.
  - Record: the time of the first frame of the test (today: 1.0 s to 1.2 s, measured).
- Part E — optional Nsight run (`nsys`, OpenGL trace), same steps as parts A to D in one capture.
  - Read: time in `glGetBufferSubData` and `glMapBufferRange`; `glDrawArrays` count per frame; the gap before the first draw of each frame.
  - Record `nvidia-smi` load at 1 s steps at the same time, as for `gpu-1336.log`.
- Reference values of today (measured, this trace): see "Frame classes".

## Left to the builder
- The class, struct, method and switch names.
- The exact home of each generic helper, inside the rule in Constraints.
- The file that lists the diagnostic switches (master has no such index).
- The slice size of a direct upload, and the buffer usage hint.
- The index list of an LOD pass: a client pointer or a stream index buffer.
- The interval of the marker timer.
- The form of the start-up switches (environment variable or hidden setting).
- How `GLTestHarness` sets a view that sees a part of an entity.
- The window fixture of the #73 test, when the navlib branch is not merged yet.

## Follow-up tickets to file
- Ticket texts of #73, #67 and #65: the cloud has about 414.7 million points, not 207 million; there is no second pass.
- #65 text: the `glMapBufferRange` stalls belong to the auto-pick read (#73).
- Old path, SF with the display program: one SF upload per chunk per frame, and an unused color buffer (`:3168`-`:3177`, `:6137`).
  - The cached path removes it. The ticket covers clouds that stay on the old path.
- LOD visibility walk: the reset writes every cell (`ccPointCloudLOD.cpp:522`-`:529`); the test marks whole subtrees (`:559`-`:573`).
- LOD refinement pace of 50 ms and pass size of 1,048,576 points (window file `:4980`; cloud file `:2888`).
- Clouds with a visibility table: one visibility upload per chunk per frame (`:2953`-`:2983`).
- Blend is on for every cloud that shows colors (`:3659`-`:3664`). Its GPU cost is not measured. Filed: #77 (zoomed-out GPU limit).
- The mesh indexed layout can draw from the cloud cache buffers: one GPU copy of the vertices.
- Spatial order of the points, if step 3 culls too little.
- A frame-rate test that keeps LOD on. Now in scope: "LOD frame-rate test", step 2 first task.
- The mesh caches join the GPU memory budget.

## Owner answers (2026-11-27)
1. Point count: "414.7" (million). The trace is right; the tickets said 207 million.
2. Level 0 while moving: "B but it should be a configurable threshold". See approach 4 of #65.
3. Budget: "Make it configurable". See the GPU memory budget section.

## Glossary
- **Full-draw frame**: a frame that sends every point of the cloud; the frame class that the frame-rate test measures.
- **LOD level-0 frame**: the first pass of an LOD cycle, drawn while the camera moves; it clears the picture first.
- **LOD refinement frame**: a later pass that adds points on the kept picture when the camera is still.
- **LOD pass**: one draw of at most 1,048,576 points that the LOD structure chooses; the unit that #65 makes cheaper.
- **Index map**: the list of point indexes of one LOD pass; with the cache it is the only data sent per pass.
- **LOD cell**: a node of the LOD octree; the visibility reset and test walk these.
- **Chunk (`ccChunk`)**: today's unit of 65,536 points with its own VBOs; the reason for 6,329 draw calls.
- **Block**: a range of 65,536 points in cloud order with one bounding box; the unit of the frustum cull.
- **Cloud GPU cache**: the per-cloud owner of the whole-cloud buffers; the one change that #67, #65, #69 and #71 share.
- **Buffer slot (`ccGLBufferSlot`)**: one cached GL buffer with the stamp values it was built from; reused from the mesh cache.
- **Change stamp**: the value a cache compares to know that a buffer is stale; reused from the mesh cache.
- **Stale**: built from data that has changed since; the state that starts a build.
- **Failed mark**: the state that keeps a cloud off the cached path after a failure, until its data changes.
- **Old path**: today's cloud draw code; the reference picture and the path of every cloud that is not a candidate.
- **Stream buffers**: the static GL buffers that take one chunk or one LOD pass per upload; the per-frame cost on the old path.
- **Stride-decimated draw (`decimStep`)**: a draw of every n-th point of each block through the attribute stride; no CPU work per point.
- **Display program**: the GLSL 120 program of the cloud draw; the cached path needs it.
- **Resident**: all points of the cloud are in GPU buffers; the state that #71 tests against the budget.
- **Budget**: the byte limit for cloud cache buffers; it replaces the allocation failure as the normal limit.
- **Frustum**: the volume that the camera sees; a block outside it draws no pixel.
- **Clip space**: the coordinates after the projection; the frustum test is six sign tests there.
- **Auto-pick**: the function that sets the rotation center to the surface point at the screen center.
- **PBO**: a GL buffer that receives `glReadPixels` data without a wait; the pick reads it later.
- **Pick request**: one depth read with its marker and its camera; the unit that replaces the blocking read.
- **Marker (GL query)**: a GL object that tells when the GPU passed a point of the command stream; it makes the read safe.
- **Blocking read**: a GL call that returns only when the GPU has done the earlier commands; the stall of #73.
- **GPU-bound**: the GPU needs more time per frame than the CPU; a shorter CPU wait then gives no frame-rate gain.
- **Back-pressure**: the wait of the CPU for a full GPU; the block of #73 is this wait.
- **Painted camera**: the camera of the last 3D paint, kept by branch `navlib-3d-mouse`; the pick request can use it after the merge.
- **Share group**: the set of GL contexts that see the same buffers; the slot uses it to know that a buffer is usable.
- **Statistics record**: the counters of one paint; the tests and the measurement read the same record.
- **Switch**: a start-up setting that turns one change off; it gives "before" and "after" from one build.
- **SF**: scalar field; one value per point, shown as a color through a color scale.
- **Entity picking**: the pass that draws each entity in one color to find the clicked entity.
