# Mesh acceleration: every technique, implemented and tested (draft)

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
3. Every mesh on the cached path: #7 (hidden vertices), #9 (several materials or textures), hidden SF values (no ticket yet).
4. Fewer triangles while moving on the cached path: a "Triangles drawn while moving" setting, default high like `ccGLDefaultMovingCloudPointCount`.
5. Frustum culling with spatial blocks: #19.
6. Many small meshes in fewer draw calls: #59.
7. Normals as lines on a cached mesh: #63.
- Each technique has tests and a measurement.

## Glossary
- **Cached path**: the mesh draws from its GPU cache (`ccMeshVertexCache`, `ccMeshIndexCache`).
- **`glBegin` fallback**: the old per-triangle draw; slow; kept for the cases above.
