# GPU memory budget for every object, with priority per object (#112)

## Intent
- One video memory budget covers all GPU buffers of clouds and meshes.
- Objects held in VRAM keep many more points on screen while the view moves (414.7M points in 6.8 ms vs about 265k in 49.2 ms on the old path, #65).
- So the budget decides which objects stay fast; a priority per object lets the user say which objects matter.
- The user changes priorities while working, to focus where they need.

## Owner rulings (2026-11-28, verbatim)
- "everything should be in the budget"
- "we discussed this, we're setting a budget for everything" (meshes included)
- "do #112 first"
- "i would also like to add the option to display the percentage sliders on the main screen so real time prioritization can happen so people can focus where they need"
- "Actually, bifurcating the priorities seems not as useful as per object, thoughts?" → controller proposal: levels High / Normal / Low per object, focus on selection, main-screen panel; owner: "Yes, that sounds good"
- Side note (draw order picks the winner among equal levels) → owner: "don't allow matching priorities" → controller asked; owner chose "Ordered list": each object has its own place 1, 2, 3...; rows are dragged in the panel; a new object goes to the bottom; no two objects tie. This replaces the levels High / Normal / Low.
- Superseded: the per-kind shares ("the GB per object type", "percentages by type", "they're a QoS", "with a minimum that can expand", "50/50 is fine").

## Goals
- One total: Automatic (half the dedicated VRAM, else 2 GiB, as today) or a size in GiB.
- Every object has its own place in one priority list (1 = most important). No two objects share a place.
- A new object goes to the bottom of the list.
- When memory is short, the app frees whole objects from the bottom of the list up. The draw order never decides.
- Every GPU buffer of an object counts: the cloud cache, the old cloud `vboSet`, the mesh vertex and index caches.
- An object that does not fit draws without its GPU buffers (from RAM), as Task 17 does for large clouds; it never disappears.
- Focus on selection: when on, the selected objects rank above every other object (in their list order) while they stay selected.
- A main-screen panel lists the objects in priority order with their VRAM use; the user drags rows to reorder.

## Non-goals
- Frame-time limits and target fps: #110.
- Kinds other than clouds and meshes (polylines, normals as lines): added only when measured to matter (#110 item 8).
- Partial residency of one object: all-or-none stays (owner ruling of #71).
- Per-object numeric priorities or percentages.

## Anti-goals
- A priority change or a selection change that freezes the view: freeing memory releases buffers; it never rebuilds in the same frame.
- An object that disappears because it lost its GPU buffers.

## Approaches
- **A (chosen): one ordered priority list; eviction from the bottom.** No ties, so the winner is always the one the user put higher.
- A0 (replaced 2026-11-28): levels High / Normal / Low, ties broken by least recently drawn. Dropped: between two visible objects of one level, the draw order picked the winner.
- B: per-kind shares with guaranteed minimums. Dropped by the owner: kind shares cannot tell two large clouds apart.
- C: a percentage or a number per object. Rejected: many sliders that must sum to 100 are hard to use.

## Design
### Accounting (generic, `libs/qCC_db`)
- `ccGLMemoryBudget` stays the one total of the process (renamed in use from "clouds" to every object).
- New generic class `ccGLMemoryResidency` beside it: a list of holders, each with a rank (an integer; smaller = more important), a selected flag and its bytes.
- Holders of one object share its rank. Two objects never share a rank.
- A reserve of N bytes by a holder of rank R:
  - fits the free room: taken;
  - else: the class names eviction targets, resident holders of rank above R (less important), largest rank first, until N fits; the bytes are not taken in that frame; the asker retries at its next draw;
  - else (no such targets): refused; the asker draws from RAM.
- A target drawn earlier in the same frame is still a target: it releases at its next draw (or at the end of the paint).
- A lower total, or a reorder that puts a resident object below a refused one, names targets the same way.
- `ccGLMemoryReservation` (Task 17) registers its holder with this class; the holder API stays the same.

### Eviction
- An eviction target gives back all its buffers at its next draw (GUI thread, its own context), through the paths Task 17 already uses (`releaseBuffers`, the old `releaseVBOs`, the mesh cache `releaseAll`).
- A hidden object that is a target gives back at once: it has no next draw. Its context is made current for the release, or the release waits for the next paint of its window (builder's choice; no destructor needs a current context).
- An evicted object draws from RAM and retries when room returns (Task 17 retry rule).
- A still view builds the GPU copy of a large (LOD) cloud when its place and the budget give it room (owner, 2026-11-29: "yes, build the GPU copy in a still view if it's in the priority and budget"). Today a still LOD frame never asks (`ccPointCloud.cpp` ~4045-4062, ~4650), so a raised cloud reaches VRAM only when the view moves. This changes the #65 design.

### What counts
- Cloud: the whole-cloud cache (Task 17), and the old `vboSet` of any cloud size (closes the gap of #112).
- Mesh: `ccMeshVertexCache` and `ccMeshIndexCache` bytes.
- A parent ccMesh and its sub-meshes are one object: one place in the list, one row in the panel; they stay in VRAM together or leave together. (Owner, 2026-11-28: "Part of parent".)
- One object reserves once per draw, before any build, for all the caches of that draw; an eviction target is a whole object (every holder of its owner).
- A refused cloud of any size draws without VBOs (client arrays from RAM); above `minLODPointCount` it keeps the bounded Task 17 path.
- A refused mesh draws without its caches (the existing uncached mesh path).

### Priority list and focus
- The rank is a property of the object, saved as metadata (key `gpuRank`), so a BIN file keeps the order. (Controller's call.)
- An object with no rank gets the bottom place at its first draw (one more than the largest rank in use).
- Two objects with one rank (two files loaded): the one loaded later moves to the bottom. (Controller's call.)
- The panel shows places 1, 2, 3... with no gaps; the stored ranks may have gaps.
- The right-click menu of an object: "GPU priority" → "Move to top" / "Move to bottom". (Controller's call; the panel is the main editor.)
- Focus on selection: one check box, in the panel and in Display settings; default off; persisted (key `gpuFocusSelection`, group `OpenGL`). (Controller's call.)

### Settings and UI
- Display settings: the total row is renamed "GPU memory budget" (from "GPU memory budget for clouds"); it keeps key `cloudGPUBudget` so existing settings carry over.
- Main-screen panel: a dock widget "GPU memory": the total and the bytes in use; one row per cloud or mesh in the open files, drawn or not (owner, 2026-11-29: "Everything should have a row if it's in the file, otherwise you couldn't change it's priority"), in priority order: place, name, VRAM in use, state; rows are dragged to reorder; the focus check box.
- The state column shows only "VRAM" or "RAM": where the object's data is drawn from (owner, 2026-11-29: "One column, VRAM vs RAM. Optional column for debugging that has the reason").
- An optional "Reason" column, hidden by default, says why a RAM object is not in VRAM: "Over budget" (refused or evicted), "GPU error" (the driver allocation failed), "GPU copy off", "Not drawn" (hidden or not painted yet). (Value names: controller's call.)
- The reason column is shown or hidden from the header's right-click menu; its visibility persists. (Controller's call.)
- The panel is shown or hidden from the Display menu; its visibility persists.
- A change applies at the next frame.

## Tests
- Unit (no GL): eviction from the largest rank; an asker never evicts a smaller rank; draw order does not change the result; refused when no target; a lower total names targets; a reorder names targets; focus raises the selected holders above all others.
- GL: a mesh refused by the budget draws uncached, same image as the uncached path; a small refused cloud has `vboSize() == 0` and `inUse() <= limit()`; an eviction target releases at its next draw and the asker builds after; a hidden target releases.
- UI: the menu moves an object to the top or bottom; the rank saves and loads with a BIN file; a duplicate rank on load moves to the bottom; the panel lists in order and a drag reorders; focus toggle persists.
- Owner check: two large clouds and a large mesh, a small total; drag one cloud to place 1 and see it keep full detail; select the other with focus on and see the detail move.

## Left to the builder
- The panel layout and the Display menu text.
- The hidden-object release mechanism (see Eviction).

## Glossary
- **Resident**: the object holds all its GPU buffers and draws from VRAM.
- **Eviction target**: a resident object that must give back all its buffers for a higher-ranked one.
- **All-or-none residency**: an object has all its GPU buffers or none (#71 ruling).
- **Old `vboSet`**: the cloud's older per-chunk GPU buffers, used without the whole-cloud cache.
- **Focus on selection**: selected objects rank above all others while selected.
- **Rank**: the stored place of an object in the priority list; smaller is more important.
