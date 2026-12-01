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
#   CC_PERF_MESH          triangles for the mesh draw benches    default 20000000
#   CC_PERF_MESH_OVER     "When moved, decimate meshes over"     default 2500000 (the application default)
#   CC_PERF_CLOUD         points for the cloud draw bench        default 55000000
#   CC_PERF_CLOUD_OVER    "When moved, decimate clouds over"     default 50000000 (the application default)
#                         The cloud must be bigger than this: the LOD structure starts only above it.
#   CC_PERF_FRAMES        frames per draw series                 default 21
#
# Rules: run on an idle machine, from a clean committed tree, with nothing else building.
# The order flips each round (A B, then B A), so a slow drift of the machine hits both builds alike.
# Each output line: round=<n> build=<branch|baseline> bench=<name> <the bench's own line>.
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
mesh="${CC_PERF_MESH:-20000000}"
meshOver="${CC_PERF_MESH_OVER:-2500000}"
cloud="${CC_PERF_CLOUD:-55000000}"
cloudOver="${CC_PERF_CLOUD_OVER:-50000000}"
frames="${CC_PERF_FRAMES:-21}"

if ((cloud <= cloudOver)); then
	echo "compare-with-upstream: CC_PERF_CLOUD ($cloud) must be bigger than CC_PERF_CLOUD_OVER ($cloudOver), or the cloud never builds its LOD" >&2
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

# One bench call in one build folder; prefixes each stdout line, keeps stderr (warm-up lines) out of the result
Run() {
	local round="$1" name="$2" bin="$3" bench="$4"
	shift 4
	local status=0
	PATH="$qtBin:$bin:$PATH" "$bin/$bench" "$@" 2>/dev/null | sed "s|^|round=$round build=$name bench=$bench |" || status=$?
	if ((status)); then
		echo "round=$round build=$name bench=$bench FAILED exit=$status args=$*"
	fi
}

# Every bench of one round, in one build
Suite() {
	local round="$1" name="$2" bin="$3"
	if [ -n "$obj" ]; then
		Run "$round" "$name" "$bin" BenchObjLoad "$obj" "$objMb" "$objRuns"
	fi
	Run "$round" "$name" "$bin" BenchMeshDraw "$mesh" "$frames" full
	Run "$round" "$name" "$bin" BenchMeshDraw "$mesh" "$frames" full moving=1 over="$meshOver"
	Run "$round" "$name" "$bin" BenchMeshDraw "$cloud" "$frames" full scene=cloud moving=1 over="$cloudOver"
}

echo "# compare-with-upstream $(date -u +%Y-%m-%dT%H:%M:%SZ) rounds=$rounds"
echo "# branch   $branchBin ($(git -C "$here" rev-parse --short HEAD 2>/dev/null || echo '?'))"
echo "# baseline $baselineBin"
echo "# obj=${obj:-none} objMb=$objMb objRuns=$objRuns mesh=$mesh meshOver=$meshOver cloud=$cloud cloudOver=$cloudOver frames=$frames"

for ((r = 1; r <= rounds; r++)); do
	if ((r % 2)); then
		Suite "$r" branch "$branchBin"
		Suite "$r" baseline "$baselineBin"
	else
		Suite "$r" baseline "$baselineBin"
		Suite "$r" branch "$branchBin"
	fi
done
