# Mesh acceleration: every technique, implemented and tested (draft)

## Owner rulings (2026-11-29, verbatim)
- "let's get the mesh acceleration finished"
- "finished means all acceleration techniques are implemented and tested for meshes"
- "shouldn't we keep the decimate setting just in case?" → controller: yes; the `glBegin` fallback stays for hidden SF values, no shader, and GPU errors. #7 and #9 no longer remove `decimateMeshBox` / `decimateMeshOnMove`.
- "fewer triangles drawn while moving would be optional on the fast path, right?" → yes; "default high, like clouds".

## Techniques (controller's list, waiting for the owner's confirmation)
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
