#!/usr/bin/env bash
# Times the same benches on two builds, alternating between them, and prints every round.
# The process around it (making the baseline branch, building it, the measuring rules) is in
# docs/perf/compare-with-upstream.md.
#
# Use (Git Bash): scripts/perf/compare-with-upstream.sh [rounds]
#
# Settings (environment variables; every one has a default):
#   CC_PERF_BRANCH_BIN    bench folder of this branch            default <this worktree>/build/bin
#   CC_PERF_BASELINE_BIN  bench folder of the upstream baseline  default <main checkout>/.claude/worktrees/upstream-timing/build/bin
#   CC_PERF_QT_BIN        Qt bin folder (DLLs)                   default M:/Qt/6.11.2/msvc2022_64/bin
#   CC_PERF_OBJ           OBJ file for BenchObjLoad; empty skips the OBJ load bench
#   CC_PERF_OBJ_MB        size in MB to generate when CC_PERF_OBJ does not exist   default 1024
#   CC_PERF_OBJ_RUNS      loads per BenchObjLoad call            default 3
#   CC_PERF_MESH_OVER     "When moved, decimate meshes over": the base of the mesh sizes   default 2500000 (the
#                         application default). Decimation itself stays off in every cell (same work on both builds)
#   CC_PERF_CLOUD_OVER    "When moved, decimate clouds over": the base of the cloud sizes  default 10000000 (the
#                         library default; 10x the application default of 50 M would be 500 M points, beyond the
#                         memory of one build)
#   CC_PERF_LITTLE_PCT    "a little over the limit", in % of it  default 120
#   CC_PERF_LOT_PCT       "a lot over the limit", in % of it     default 1000
#   CC_PERF_FRAMES        frames per draw series                 default 21
#   CC_PERF_OUT_DIR       folder of the result files             default <this worktree>/docs/perf/results
#
# Results: every line goes to the screen and to <out>/compare-<UTC time>-<branch commit>-vs-<baseline commit>.log.
# At the end, scripts/perf/summarize-compare.sh writes the summary to the same name with .md, and prints it,
# and the summary for us (with the old drawing method rows) to the same name with .internal.md.
#
# Rules: run on an idle machine, from a clean committed tree, with nothing else building.
# The order flips each round (A B, then B A), so a slow drift of the machine hits both builds alike.
# Each output line: round=<n> build=<branch|baseline> bench=<name> scenario=<s> object=<mesh|cloud> size=<little|lot> n=<count>
#   <the bench's own line>. The sent counts on each line show the work done (both builds).
# Scenarios (BenchMeshDraw scenario=, issue #201): view, orbit, zoom, colors, cut. Each call draws at 1920 x 1080 with the
# application defaults of its build, the object centred; orbit is the only moving camera (moving=1).
set -euo pipefail

rounds="${1:-5}"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
common="$(cd "$here" && cd "$(git rev-parse --git-common-dir)/.." && pwd)"

branchBin="${CC_PERF_BRANCH_BIN:-$here/build/bin}"
baselineBin="${CC_PERF_BASELINE_BIN:-$common/.claude/worktrees/upstream-timing/build/bin}"
qtBin="${CC_PERF_QT_BIN:-M:/Qt/6.11.2/msvc2022_64/bin}"
obj="${CC_PERF_OBJ:-}"
objMb="${CC_PERF_OBJ_MB:-1024}"
objRuns="${CC_PERF_OBJ_RUNS:-3}"
meshOver="${CC_PERF_MESH_OVER:-2500000}"
cloudOver="${CC_PERF_CLOUD_OVER:-10000000}"
littlePct="${CC_PERF_LITTLE_PCT:-120}"
lotPct="${CC_PERF_LOT_PCT:-1000}"
frames="${CC_PERF_FRAMES:-21}"
outDir="${CC_PERF_OUT_DIR:-$here/docs/perf/results}"

if ((littlePct <= 100 || lotPct <= littlePct)); then
	echo "compare-with-upstream: need 100 < CC_PERF_LITTLE_PCT ($littlePct) < CC_PERF_LOT_PCT ($lotPct): every size is over the limit" >&2
	exit 2
fi

# PATH entries must be POSIX paths in Git Bash: the colon of "M:/..." splits PATH
if command -v cygpath >/dev/null; then
	branchBin="$(cygpath -u "$branchBin")"
	baselineBin="$(cygpath -u "$baselineBin")"
	qtBin="$(cygpath -u "$qtBin")"
fi

for bin in "$branchBin" "$baselineBin"; do
	for exe in BenchMeshDraw BenchObjLoad; do
		if [ ! -x "$bin/$exe.exe" ] && [ ! -x "$bin/$exe" ]; then
			echo "compare-with-upstream: $exe not found in $bin (build it first; see docs/perf/compare-with-upstream.md)" >&2
			exit 2
		fi
	done
done

# A tracked change that is not committed would make the commit in the log name other code: refuse it.
# Untracked files are not checked (notes, stack dumps); a source file must be tracked to be built.
for bin in "$branchBin" "$baselineBin"; do
	if ! dirty="$(git -C "$bin" status --porcelain --untracked-files=no 2>&1)"; then
		echo "compare-with-upstream: $bin is not in a git work tree: cannot name the commit it was built from" >&2
		exit 2
	fi
	if [ -n "$dirty" ]; then
		echo "compare-with-upstream: the work tree of $bin has uncommitted changes; commit or set them aside first" >&2
		echo "$dirty" | head -5 >&2
		exit 2
	fi
done

# A stale bench would time old code: ask the build's own Ninja (dry run, -n) whether the benches are up to date.
# Ninja compares the outputs with every source and build file, uncommitted edits included. Nothing is built here.
for bin in "$branchBin" "$baselineBin"; do
	buildDir="$(cd "$bin/.." && pwd)"
	ninjaExe="$(sed -n 's/^CMAKE_MAKE_PROGRAM:FILEPATH=//p' "$buildDir/CMakeCache.txt" 2>/dev/null)"
	if [ -z "$ninjaExe" ]; then
		echo "compare-with-upstream: no CMAKE_MAKE_PROGRAM in $buildDir/CMakeCache.txt: cannot tell whether the benches are up to date" >&2
		exit 2
	fi
	if ! pending="$("$ninjaExe" -C "$buildDir" -n BenchMeshDraw BenchObjLoad 2>&1)"; then
		echo "compare-with-upstream: Ninja failed in $buildDir:" >&2
		echo "$pending" >&2
		exit 2
	fi
	if ! grep -q '^ninja: no work to do\.' <<<"$pending"; then
		echo "compare-with-upstream: the benches in $buildDir are out of date; build BenchMeshDraw and BenchObjLoad first" >&2
		echo "$pending" | head -5 >&2
		exit 2
	fi
done

# One bench call in one build folder; prefixes each stdout line with the round, the build and the cell,
# keeps stderr (warm-up lines) out of the result
Run() {
	local round="$1" name="$2" bin="$3" cell="$4" bench="$5"
	shift 5
	local status=0
	PATH="$qtBin:$bin:$PATH" "$bin/$bench" "$@" 2>/dev/null | sed "s|^|round=$round build=$name bench=$bench $cell |" || status=$?
	if ((status)); then
		echo "round=$round build=$name bench=$bench $cell FAILED exit=$status args=$*"
	fi
}

# Every cell of one round, in one build: scenario (a real user action) x object (mesh, cloud) x size (little, lot over
# the limit). Decimation is off in every cell (owner ruling), so neither build thins the object out.
# The L.O.D. switch is not an axis: with decimation off it changes nothing in either build.
# orbit turns the camera (moving=1); every other scenario is a still camera.
Suite() {
	local round="$1" name="$2" bin="$3"
	if [ -n "$obj" ]; then
		Run "$round" "$name" "$bin" "object=obj" BenchObjLoad "$obj" "$objMb" "$objRuns"
	fi
	local scenario object over size pct n scene
	local -a moving
	for scenario in view orbit zoom colors cut; do
		moving=()
		if [ "$scenario" = orbit ]; then moving=(moving=1); fi
		for object in mesh cloud; do
			if [ "$object" = mesh ]; then over=$meshOver scene=grid; else over=$cloudOver scene=cloud; fi
			for size in little lot; do
				if [ "$size" = little ]; then pct=$littlePct; else pct=$lotPct; fi
				n=$((over * pct / 100))
				Run "$round" "$name" "$bin" "scenario=$scenario object=$object size=$size n=$n" \
					BenchMeshDraw "$n" "$frames" full scene=$scene scenario=$scenario decimate=0 "${moving[@]}"
			done
		done
	done
}

# The commit of a build folder: the worktree that holds it (<worktree>/build/bin), '?' when it is not in one
CommitOf() {
	git -C "$1" rev-parse --short HEAD 2>/dev/null || echo '?'
}

branchCommit="$(CommitOf "$branchBin")"
baselineCommit="$(CommitOf "$baselineBin")"
stamp="$(date -u +%Y%m%dT%H%M%SZ)"
mkdir -p "$outDir"
log="$outDir/compare-$stamp-$branchCommit-vs-$baselineCommit.log"
summary="${log%.log}.md"
internalSummary="${log%.log}.internal.md"

{
	echo "# compare-with-upstream $(date -u +%Y-%m-%dT%H:%M:%SZ) rounds=$rounds"
	echo "# branch   $branchBin ($branchCommit)"
	echo "# baseline $baselineBin ($baselineCommit)"
	echo "# obj=${obj:-none} objMb=$objMb objRuns=$objRuns meshOver=$meshOver cloudOver=$cloudOver littlePct=$littlePct lotPct=$lotPct frames=$frames"

	for ((r = 1; r <= rounds; r++)); do
		if ((r % 2)); then
			Suite "$r" branch "$branchBin"
			Suite "$r" baseline "$baselineBin"
		else
			Suite "$r" baseline "$baselineBin"
			Suite "$r" branch "$branchBin"
		fi
	done
} | tee "$log"

{
	echo "# Compare with upstream: branch $branchCommit, baseline $baselineCommit, $rounds round(s)"
	echo ""
	grep '^# ' "$log" | sed 's/^# /- /'
	echo ""
	"$here/scripts/perf/summarize-compare.sh" "$log"
} >"$summary"
{
	echo "# Compare with upstream (for us, with the old drawing method): branch $branchCommit, baseline $baselineCommit, $rounds round(s)"
	echo ""
	grep '^# ' "$log" | sed 's/^# /- /'
	echo ""
	"$here/scripts/perf/summarize-compare.sh" --internal "$log"
} >"$internalSummary"
echo
cat "$summary"
echo
echo "log:     $log"
echo "summary: $summary"
echo "for us:  $internalSummary"
