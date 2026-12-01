#!/usr/bin/env bash
# Measures the factors of the one "decimate while moving" setting (task 15): ccGLCachedMeshMovingFactor and
# ccGLCachedCloudMovingFactor (libs/qCC_db/include/ccGLDecimStep.h). Run it on an idle machine.
#
# Use: MeasureMovingFactor.sh <folder of BenchMeshDraw.exe>      (Git Bash; the Qt bin folder must be on PATH)
#
# Method, for each kind (full frame time: glFinish inside the timed region; the median of the frames):
#   1. Slow path: a moving frame of one object just above the default setting, its cache off (BenchMeshDraw "perframe").
#   2. Cached path: moving frames of objects of several sizes, cache on: pairs (count sent, ms).
#   3. The cached count whose time equals the slow-path time, on the least-squares line through the pairs; the line says
#      EXTRAPOLATED when the slow-path time is outside the measured cached times.
#   4. factor = floor(count / default setting).
# The defaults are those of ccGui::ParamStruct (minLoDMeshSize, minLoDCloudSize): keep them equal by hand.
# The largest sizes are what one object can hold in the GPU budget of the machine (a 150M-point cloud did not fit on an
# RTX 4090 with the automatic budget; a 200M-triangle mesh did not either, so the mesh sizes are 4 meshes per scene).
set -euo pipefail

BIN="${1:?folder of BenchMeshDraw.exe}"
BENCH="$BIN/BenchMeshDraw"
MESH_DEFAULT=2500000
CLOUD_DEFAULT=50000000

# Reads "<count> <ms>" pairs on stdin; prints the count at the target ms of the least-squares line ms = a + b x count,
# and whether the target is inside the measured ms range (inside) or not (EXTRAPOLATED)
Crossing() {
	awk -v target="$1" '
		{ n++; sx += $1; sy += $2; sxx += $1 * $1; sxy += $1 * $2; if (n == 1 || $2 < lo) lo = $2; if (n == 1 || $2 > hi) hi = $2 }
		END {
			d = n * sxx - sx * sx
			if (n < 2 || d == 0) { print "0 NO-FIT"; exit }
			b = (n * sxy - sx * sy) / d; a = (sy - b * sx) / n
			if (b <= 0) { print "0 NO-FIT(slope<=0)"; exit }
			printf "%.0f %s(a=%.3fms,b=%.4fms/M)\n", (target - a) / b, (target >= lo && target <= hi) ? "inside" : "EXTRAPOLATED", a, b * 1e6
		}'
}

Field() { sed -E "s/.* $1=([0-9.]+).*/\1/"; }

if [ "${1:-}" = "--fit" ]; then
	# test hook: MeasureMovingFactor.sh --fit <target ms> < pairs
	Crossing "$2"
	exit 0
fi

echo "== mesh (default setting $MESH_DEFAULT triangles)"
slowLine=$("$BENCH" 3000000 21 full moving=1 over=$MESH_DEFAULT 2>/dev/null | grep '^static perframe')
slowMs=$(echo "$slowLine" | Field ms)
echo "slow: 3000000 triangles, sent $(echo "$slowLine" | Field trianglesSent), ms=$slowMs"
pairs=""
for per in 5000000 10000000 15000000 20000000 25000000; do
	line=$("$BENCH" $per 11 full moving=1 count=4 over=$MESH_DEFAULT 2>/dev/null | grep '^static cached path=Cached' || true)
	if [ -n "$line" ]; then
		sent=$(echo "$line" | Field trianglesSent)
		ms=$(echo "$line" | Field ms)
		echo "cached: 4 x $per triangles, sent $sent, ms=$ms"
		pairs+="$sent $ms"$'\n'
	else
		echo "cached: 4 x $per triangles, not on the cached path (budget)"
	fi
done
read -r count how <<<"$(printf '%s' "$pairs" | Crossing "$slowMs")"
echo "mesh: cached count at ${slowMs} ms = $count $how; factor = $((count / MESH_DEFAULT))"

echo "== cloud (default setting $CLOUD_DEFAULT points)"
pairs=""
cloudSlowMs=""
for size in 55000000 75000000 100000000 125000000; do
	out=$("$BENCH" $size 11 full scene=cloud moving=1 over=$CLOUD_DEFAULT 2>/dev/null || true)
	if [ -z "$cloudSlowMs" ]; then
		slowLine=$(echo "$out" | grep '^moving perframe')
		cloudSlowMs=$(echo "$slowLine" | Field ms)
		echo "slow: $size points, sent $(echo "$slowLine" | Field pointsSent), ms=$cloudSlowMs"
	fi
	line=$(echo "$out" | grep '^moving cached path=Cached' || true)
	if [ -n "$line" ]; then
		sent=$(echo "$line" | Field pointsSent)
		ms=$(echo "$line" | Field ms)
		echo "cached: $size points, sent $sent, ms=$ms"
		pairs+="$sent $ms"$'\n'
	else
		echo "cached: $size points, not on the cached path (budget)"
	fi
done
read -r count how <<<"$(printf '%s' "$pairs" | Crossing "$cloudSlowMs")"
echo "cloud: cached count at ${cloudSlowMs} ms = $count $how; factor = $((count / CLOUD_DEFAULT))"
