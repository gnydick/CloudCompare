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
- Superseded: the per-kind shares ("the GB per object type", "percentages by type", "they're a QoS", "with a minimum that can expand", "50/50 is fine").

## Goals
- One total: Automatic (half the dedicated VRAM, else 2 GiB, as today) or a size in GiB.
- Every object has a priority: High, Normal (default) or Low.
- When memory is short, the app frees whole objects: Low first, then Normal, then High; least recently drawn first within a level.
- Every GPU buffer of an object counts: the cloud cache, the old cloud `vboSet`, the mesh vertex and index caches.
- An object that does not fit draws without its GPU buffers (from RAM), as Task 17 does for large clouds; it never disappears.
- Focus on selection: when on, the selected objects count as High while they stay selected.
- A main-screen panel lists the objects with their VRAM use and their priority, which the user can change there.

## Non-goals
- Frame-time limits and target fps: #110.
- Kinds other than clouds and meshes (polylines, normals as lines): added only when measured to matter (#110 item 8).
- Partial residency of one object: all-or-none stays (owner ruling of #71).
- Per-object numeric priorities or percentages.

## Anti-goals
- A priority change or a selection change that freezes the view: freeing memory releases buffers; it never rebuilds in the same frame.
- An object that disappears because it lost its GPU buffers.

## Approaches
- **A (chosen): priority levels per object, eviction by level then least recently drawn.** Easy to use with many objects; exact enough to focus.
- B: per-kind shares with guaranteed minimums. Dropped by the owner: kind shares cannot tell two large clouds apart.
- C: a percentage or a number per object. Rejected: many sliders that must sum to 100 are hard to use.

## Design
### Accounting (generic, `libs/qCC_db`)
- `ccGLMemoryBudget` stays the one total of the process (renamed in use from "clouds" to every object).
- New generic class `ccGLMemoryResidency` beside it: a list of holders, each with a priority level, a last drawn frame and its bytes.
- A reserve of N bytes by a holder of level P:
  - fits the free room: taken;
  - else: the class names eviction targets, holders of level below P, or of level P drawn less recently, in eviction order, until N fits; the bytes are not taken in that frame; the asker retries at its next draw;
  - else (no such targets): refused; the asker draws from RAM.
- A lower total, or a priority change that makes a resident holder rank below a refused one, names targets the same way.
- `ccGLMemoryReservation` (Task 17) registers its holder with this class; the holder API stays the same.

### Eviction
- An eviction target gives back all its buffers at its next draw (GUI thread, its own context), through the paths Task 17 already uses (`releaseBuffers`, the old `releaseVBOs`, the mesh cache `releaseAll`).
- A hidden object that is a target gives back at once: it has no next draw. Its context is made current for the release, or the release waits for the next paint of its window (builder's choice; no destructor needs a current context).
- An evicted object draws from RAM and retries when room returns (Task 17 retry rule).

### What counts
- Cloud: the whole-cloud cache (Task 17), and the old `vboSet` of any cloud size (closes the gap of #112).
- Mesh: `ccMeshVertexCache` and `ccMeshIndexCache` bytes.
- A refused cloud of any size draws without VBOs (client arrays from RAM); above `minLODPointCount` it keeps the bounded Task 17 path.
- A refused mesh draws without its caches (the existing uncached mesh path).

### Priority and focus
- The priority is a property of the object: Properties panel row "GPU priority" (High / Normal / Low), and the object's right-click menu.
- It is saved with the object as metadata (key `gpuPriority`), so a BIN file keeps it. (Controller's call.)
- Focus on selection: one check box, in the panel and in Display settings; default off; persisted (key `gpuFocusSelection`, group `OpenGL`). (Controller's call.)

### Settings and UI
- Display settings: the total row is renamed "GPU memory budget" (from "GPU memory budget for clouds"); it keeps key `cloudGPUBudget` so existing settings carry over.
- Main-screen panel: a dock widget "GPU memory": the total and the bytes in use; one row per object with GPU buffers or a refused reserve: name, VRAM in use, resident or from RAM, priority (editable); the focus check box.
- The panel is shown or hidden from the Display menu; its visibility persists.
- A change applies at the next frame.

## Tests
- Unit (no GL): eviction order (level, then least recently drawn); a High asker evicts Low and Normal but never another High drawn more recently; refused when no target; a lower total names targets; a priority change names targets; focus raises the selected holders.
- GL: a mesh refused by the budget draws uncached, same image as the uncached path; a small refused cloud has `vboSize() == 0` and `inUse() <= limit()`; an eviction target releases at its next draw and the asker builds after; a hidden target releases.
- UI: the priority row and menu set the property; it saves and loads with a BIN file; the panel lists the objects and edits the priority; focus toggle persists.
- Owner check: two large clouds and a large mesh, a small total; set one cloud High and see it keep full detail; select the other with focus on and see the detail move.

## Left to the builder
- The panel layout and the Display menu text.
- The hidden-object release mechanism (see Eviction).

## Glossary
- **Resident**: the object holds all its GPU buffers and draws from VRAM.
- **Eviction target**: a resident object that must give back all its buffers for a higher-ranked one.
- **All-or-none residency**: an object has all its GPU buffers or none (#71 ruling).
- **Old `vboSet`**: the cloud's older per-chunk GPU buffers, used without the whole-cloud cache.
- **Focus on selection**: selected objects rank as High while selected.
