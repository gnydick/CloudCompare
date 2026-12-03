# Compare speed with upstream CloudCompare

## What it is
- One branch, `upstream-timing`, holds upstream CloudCompare plus only our timing tools.
- The same benches run on that branch and on our branch, one after the other.
- The difference in the numbers is our work, and nothing else.

## Parts
- Baseline branch: `upstream-timing`, worktree `.claude/worktrees/upstream-timing` (in the main checkout).
- Script: `scripts/perf/compare-with-upstream.sh`.
- CLion run configuration: "Compare with upstream" (`.run/Compare with upstream.run.xml`, stored in the project).
- Benches: `BenchObjLoad` (OBJ load), `BenchMeshDraw` (mesh and cloud frame time).

## 1. Make the baseline branch (once, or when upstream moves)
1. Fetch upstream without adding a remote:
   - `git fetch --no-tags https://github.com/CloudCompare/CloudCompare.git master:refs/remotes/upstream/master`
2. Find the fork point:
   - `git merge-base master upstream/master`
   - Use the fork point, not the upstream tip. Then only our work differs.
   - 2026-12-01: the fork point is `6147c051` ("Fix clouds with per-point arrays of the wrong size (#2550)").
3. Make the worktree from the main checkout:
   - `git worktree add -b upstream-timing .claude/worktrees/upstream-timing <fork point>`
4. Fill the submodule folders at the commits the fork point names:
   - `libs/qCC_db/extern/CCCoreLib`, its `extern/nanoflann`, `libs/qPCP`, `libs/CCAppCommon/QDarkStyleSheet`.
   - Either `git submodule update --init` there, or `git archive <commit> | tar -x` into each empty folder.
5. Add the timing tools (see "Rules for the baseline tools").
6. Build with `BUILD_TESTING` on, binaries in `build/bin`.

## 2. Rules for the baseline tools
- No product code change. The app code stays byte-identical to the fork point.
- Same arguments and the same output lines as on our branch, so one script reads both.
- The baseline bench accepts `decimate=0|1` and `lod=0|1`, with the same meaning (see the `BenchMeshDraw.cpp` header).
- The baseline bench accepts `scenario=view|orbit|zoom|colors|cut` with the same set-up of each frame (issue #201, comment "Bench interface" and its addendum).
  - Issue #204 changed the cloud series of our bench: a warm-up, the scan-order cloud for zoom, colors split in switch and still pictures. The baseline bench owes the same three changes.
  - Its `cached` series prints `ms=n/a`.
- An option upstream does not have (GPU cache, culling, table change) stops with a message.
- A value upstream cannot give prints `n/a`, never `0`.
  - Exception: `culling=0` is a true value, because upstream never culls.
- `BenchObjLoad` on upstream times `ObjFilter::loadFile`. `scan_bytes` and `build` print `n/a`.
- Build-only files allowed: a `CMakePresets.json` that matches our `win-release` preset, and the qCC_db test hookup (`if ( BUILD_TESTING ) add_subdirectory( test ) endif()`).

## 3. Run the comparison
- In CLion: run "Compare with upstream".
- Or in Git Bash: `scripts/perf/compare-with-upstream.sh [rounds]` (default 5).
- The script builds nothing. Build `BenchMeshDraw` and `BenchObjLoad` in both worktrees first.
- It refuses to run when a bench is out of date (exit 2).
  - It asks each build's own Ninja (`ninja -n`, a dry run) whether the benches have pending work.
  - Ninja sees uncommitted edits too.
- It refuses to run when either worktree has uncommitted changes to tracked files (exit 2).
  - Then the commit named in the log is the code that was built.
  - Untracked files are not checked.
- Settings are environment variables. The script header lists each one and its default.
  - `CC_PERF_OBJ`: an OBJ file to time. Empty skips the OBJ bench.
  - `CC_PERF_BASELINE_BIN`, `CC_PERF_BRANCH_BIN`: the two bench folders.
  - `CC_PERF_MESH_OVER`, `CC_PERF_CLOUD_OVER`: the "When moved, decimate ... over" limits, used only as the base of the sizes. Defaults: 2.5 M triangles, 10 M points.
  - `CC_PERF_LITTLE_PCT`, `CC_PERF_LOT_PCT`: the two sizes, in % of the limit. Defaults: 120 and 1000.
  - `CC_PERF_FRAMES`: frames per series.
- The matrix: every cell runs on both builds with the same object and the same action.
  - scenario (a real user action, `BenchMeshDraw scenario=`):
    - `view`: the whole object on screen; nothing changes.
    - `orbit`: the camera turns once around the object (the only moving camera: `moving=1`).
    - `zoom`: 4 times closer, toward the centre.
    - `colors`: the shown scalar field switches to a second one.
      - Our cloud bench switches before every other picture. It times the switch pictures and the still pictures apart (`msSwitch=`, `msStill=`).
      - `ms=` of that line is `msSwitch`: a picture with a switch. The summary reads `ms=`.
      - `msStill` is the picture right after a switch; a picture with no switch before it is the `view` time.
    - `cut`: before each picture, one half of the object is hidden, then the other half (as the segment tool).
  - object: mesh (flat grid), cloud (colored points).
  - size: a little over the limit, a lot over the limit.
  - Picture size 1920 x 1080. The object's box centre is at the picture centre ("Zoom and center"); no stretching.
  - Each build runs with its own application defaults. Ours: GPU caches on, block culling on. Upstream: its only path.
  - Decimation is off in every cell (`decimate=0`). Neither build thins the object out.
  - The time difference itself tells the user to bring the triangle count down.
  - The L.O.D. switch is not an axis. With decimation off, it changes nothing in either build.
- A cloud series of our bench warms up first (issue #204).
  - It draws untimed pictures until 5 in a row are within 5 % of each other.
  - It gives up after 200 pictures or 3 seconds.
  - Each cloud line ends with `warmupFrames=<n> warmupSettled=<0|1>`. `0` means the speed was not steady.
  - A graphics card that saves power starts at a low clock. Then the first series of a process may not settle.
  - The summary marks such a number with "(not steady)" and counts them in its last line.
  - A line without `warmupSettled=` (a mesh line, the baseline bench today) had no warm-up. It can get no mark.
    - The summary then says, per version and object: "no warm-up yet; its speed may not be steady".
    - Its last line counts the results with no warm-up.
- A zoomed cloud has its points in scan order (`order=scan` on the line; the bench option `order=random|scan`).
  - The points follow a grid, as a scanner sweeps. Then each block of points is one small part of the object.
  - Our version skips the blocks off the screen: `blocksDrawn` is smaller than `blocksTotal`.
  - With `order=random` every block spreads over the whole object, and no view skips one.
  - The baseline bench must make the same cloud for `scenario=zoom`. Until it does, the two builds draw different clouds in that cell.
    - The summary reads `order=` (a line without it counts as random). It marks such a row with `*` and a note under the table.
- The sent counts on each line (`trianglesSent`, `pointsSent`) show the work each build did.
  - With culling on, our zoomed mesh sends fewer triangles: the blocks off the screen are skipped.
  - A cut cloud sends every point on both builds: the shader drops the hidden ones.
- Each bench call prints on stderr `BenchMeshDraw: <scenario> objectCentre=(x,y,z) viewCentre=(x,y,z)`; the two match.
- Each output line: `round=<n> build=<branch|baseline> bench=<name> scenario= object= size= n=`, then the bench's own line.
- Results go to `CC_PERF_OUT_DIR` (default `docs/perf/results`):
  - `compare-<UTC time>-<branch commit>-vs-<baseline commit>.log`: every line of the run.
  - The same name with `.md`: the summary table. The script also prints it at the end.
  - The same name with `.internal.md`: the summary for us. It adds the old drawing method on both builds (a fairness check of the setup).
- The summary (`scripts/perf/summarize-compare.sh <log>`) gives the median ms over the rounds:
  - Grouped by size (small, big), then object (point cloud, mesh).
  - Each table: one row per scenario ("Situation"), in plain words: "Just look at it", "Turn around it", "Zoom in close", "Switch colors", "Cut part away".
  - Each row: our version (cached) against the original, and "times faster".
  - Only real-world situations are reported. The bench's one-moved-point series is left out.
  - The `.internal.md` adds the old drawing method on both builds.
  - It also works on an old log (before `scenario=`): its rows show as "Just look at it".
    - Those runs drew a 256 x 256 picture, not 1920 x 1080. The "How to read this" text does not say so.
- Results are not kept in git. `docs/perf/results/` is in `.gitignore`.

## 4. Measuring rules
- Idle machine. Nothing else builds or runs.
- Clean committed tree on both branches. Write down both commits.
- The script alternates the order each round (A then B, then B then A).
- Report every round, not only the median.
- State the configuration with every number: GPU, commits, sizes, frames.

## Pitfalls
- A Claude Code session that is isolated in one worktree cannot write to another worktree, and neither can its agents.
  - Work on `upstream-timing` from a session started in that folder.
- After a `.ui` change, the first Ninja build can miss the dialog. Build twice.
- `M:\claude-tmp\env.bat` changes into one fixed worktree. Use a copy that changes into the worktree you build.
- The CLion run configuration expects Git Bash at `C:/Program Files/Git/bin/bash.exe`.
