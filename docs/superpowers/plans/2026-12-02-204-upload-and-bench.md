# #204 Upload route and honest cloud bench — plan

- Ticket: #204 "Cached cloud path slower than the old path for big clouds".
- Spec: none; the authority is the owner's decisions on #204 (2026-12-02) and the diagnosis comment on #204.
- Branch `cloud-render-perf`, worktree `.claude/worktrees/mesh-vbo-cache`.

## Owner decisions (verbatim)
- Upload fix: "1. A" — `ccGLBufferSlot::upload` writes through `glMapBuffer`, the current `glBufferSubData` slices as fallback when the map fails. B (4 MiB slices only) is rejected.
- Bench: "2. might be difficult on a machine with power saving on the GPU to get it just right, but do your best" — warm-up before each series, switch frame and still frame reported apart, a scan-order cloud for zoom.
- Real-window measurement: "3. ticket it as todo" (#224). Not in this plan.

## Diagnosis facts (measured, #204 comment)
- Colors at 100M, cached: `glBufferSubData` in 64 MiB slices 35.5 ms, then `glDrawArrays` blocks 49.3 ms.
- Same bytes through `glMapBuffer` + `memcpy`: copy 13.3 ms, draw 0.1 ms. Switch 96.5 -> 38.5 ms (old path 45); 12M 12.4-13.8 -> 4.6 ms.
- First cache build at 100M: about 700 -> 435 ms with the map route. Still frame unchanged (9.46 ms).
- Experiment patch: `M:\claude-tmp\claude\f1335217af3a6611\648d4aad-d0f9-4a52-859f-d252f8fc76a8\scratchpad\i204\i204-tmp-experiment.patch` (reference only).
- View/orbit/zoom gaps: the first series of a process is slow on either path (GPU clock ramp 270 -> 2775 MHz). Steady state: cached equal or faster.
- Zoom culls nothing: `CloudFixtures::MakeCloud` places points at random per index.

## Global Constraints
- TDD: a failing test first (skill `machinery:testing`). Expectations come from the input (bytes written), never from a run.
- `ccGLBufferSlot` is shared by the cloud and mesh caches: both keep working; the mesh suites stay green.
- The fallback route stays reachable and tested (a test hook forces a map failure), as `ccGLBufferTestHooks` already does for other failures.
- Test tier: every new test of this plan (and every new bench smoke test) stays in the fast tier (no label): it runs at each commit. Owner, 2026-12-02: "actually, keep those tests at commit" (replaces "keep those tests in merge to main"). Keep each new test short; report its time. (The 30 s commit limit was later replaced: owner, 2026-12-02, "Just keep all tests to run on commit".)
- No new dependency. GL work on the GUI thread only.
- Build from Bash: `cmd //c "M:\claude-tmp\env.bat cmake --build --preset win-release --target <targets>"`. Run tests: `node scripts/tests/tier.mjs fast <component>` or `ctest --preset win-release -R <regex>` with `CC_TEST_REQUIRE_GL=1`.
- Commits: `git commit -m "<msg> (#204)" -- <paths>`; message ends with the two trailer lines of the session. The commit hook refuses a stale build: build first.
- Never kill a process; the owner's CloudCompare and ccViewer may be open.

## Task 1: `ccGLBufferSlot::upload` writes through `glMapBuffer`
- Tier: Fable (design and code cannot be separated: the map route, its fallback and the slot's invariants).
- Files: `libs/qCC_db/include/ccGLBufferSlot.h`, `libs/qCC_db/src/ccGLBufferSlot.cpp`, a test in `libs/qCC_db/test/` (an existing GL buffer test, or a new one).
- Behaviour:
  - `upload` writes the bytes through `glMapBuffer` (as `rebuild` already does), in the same layout and range.
  - A failed map (null pointer, or `glUnmapBuffer` false) falls back to the current `glBufferSubData` slices for that upload, and the data is still correct.
  - One way to tell which route ran (a counter or the draw stats), for the tests and the bench.
- Tests (red first):
  - The bytes read back (`glGetBufferSubData`) equal the bytes written, for a range smaller than one slice and one larger than two slices; positive control: a different input reads back different bytes.
  - The map route ran (route record).
  - Forced map failure (test hook): the fallback route ran and the bytes still match.
  - The mesh and cloud cached-draw suites stay green (`fast qCC_db`, plus the merge-labelled `TestCloudCachedDraw`, `TestMeshCachedDraw`).
- Measure after green (report, no assertion on time): `BenchMeshDraw 100000000 21 full scene=cloud scenario=colors decimate=0 series=pcpc frametimes=1` and the same with 12000000; and `hold=1` once each.

## Task 2: an honest cloud bench
- Tier: Fable.
- Files: `libs/qCC_db/test/BenchMeshDraw.cpp`, `libs/qCC_db/test/CloudFixtures.h` (or where `MakeCloud` lives), `libs/qCC_db/test/CMakeLists.txt` (smoke tests), `scripts/perf/compare-with-upstream.sh`, `scripts/perf/summarize-compare.sh`, `docs/perf/compare-with-upstream.md` only if their parsed fields change.
- Behaviour:
  - Warm-up before every timed series: untimed frames until the frame time settles (for example 5 frames in a row within 5 % of each other), with a cap (for example 3 s or 200 frames). The result line says how many warm-up frames ran and whether it settled. "Do your best": a series that did not settle is reported as such, never hidden.
  - colors: the switch frame and the still frame are reported apart (for example `msSwitch=` and `msStill=`), in both series.
  - A scan-order cloud: an option that orders the points in space (for example along a space-filling curve or by grid cell), so the blocks of a zoomed view can be culled. scenario=zoom uses it; the result line names the order.
  - The upstream comparison keeps working: if a parsed field changes, the scripts and the doc change with it.
- Tests: smoke tests for each new option and each refusal; a check that the warm-up line is present; a scan-order cloud with zoom draws fewer blocks than blocksTotal (assert on blocksDrawn, not on time).

## After the tasks
- Full suite once; final whole-branch review (Fable); comment on #204 with before/after numbers; close #204 only on the owner's word.
