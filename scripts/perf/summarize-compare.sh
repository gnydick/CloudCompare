#!/usr/bin/env bash
# Summary table of a compare-with-upstream.sh log: the median 'ms' over the rounds, per cell, series and build.
#
# Use (Git Bash): scripts/perf/summarize-compare.sh <log>     (or the log on stdin)
#
# Input lines: round=<n> build=<branch|baseline> bench=<name> object=<o> size=<s> n=<count> <series words> ... ms=<x> ...
#   The series is the two words after n=<count> (for example "static cached" or "moving perframe").
#   FAILED lines, and lines whose ms is not a number (n/a), are left out and counted.
# Output (Markdown):
#   1. "Same path": each series on both builds, and the speed-up factor = baseline ms / branch ms (above 1: the branch is faster).
#   2. "What the user gets": the branch's cached series against the baseline's perframe series of the same cell
#      (upstream has only the per-frame path; the application draws through the cache on the branch).
set -euo pipefail

gawk '
function median(list, count,    sorted, k) {
	split(list, sorted, " ")
	count = asort(sorted, sorted, "@val_num_asc")
	if (count == 0) {
		return ""
	}
	k = int((count + 1) / 2)
	return (count % 2 == 1) ? sorted[k] : (sorted[k] + sorted[k + 1]) / 2
}
function value(field) {
	return substr(field, index(field, "=") + 1)
}
function cell(o, s, n) {
	return o " " s " " n
}
/ FAILED / {
	failed++
	next
}
/^round=/ {
	build = ""; object = ""; size = ""; n = ""; series = ""; ms = ""
	for (i = 1; i <= NF; i++) {
		if ($i ~ /^build=/) build = value($i)
		else if ($i ~ /^object=/) object = value($i)
		else if ($i ~ /^size=/) size = value($i)
		else if ($i ~ /^n=/) { n = value($i); series = $(i + 1) " " $(i + 2) }
		else if ($i ~ /^ms=/) ms = value($i)
	}
	if (object == "obj" || series == "" ) {
		next
	}
	if (ms !~ /^[0-9]+(\.[0-9]+)?$/) {
		skipped++
		next
	}
	key = cell(object, size, n) SUBSEP series
	if (!(key in seen)) {
		seen[key] = 1
		order[++keys] = key
	}
	times[key, build] = times[key, build] " " ms
}
function row(label, series, b, a,    ratio) {
	ratio = (b != "" && a != "" && b > 0) ? sprintf("%.2f", a / b) : "-"
	printf("| %s | %s | %s | %s | %s |\n", label, series, (b == "" ? "-" : sprintf("%.4f", b)), (a == "" ? "-" : sprintf("%.4f", a)), ratio)
}
END {
	print "## Same path (median ms over the rounds)"
	print ""
	print "| Cell (object size n) | Series | Branch ms | Baseline ms | Speed-up factor |"
	print "|---|---|---|---|---|"
	for (k = 1; k <= keys; k++) {
		split(order[k], part, SUBSEP)
		row(part[1], part[2], median(times[order[k], "branch"]), median(times[order[k], "baseline"]))
	}
	print ""
	print "## What the user gets (branch cached against baseline perframe)"
	print ""
	print "| Cell (object size n) | Series | Branch cached ms | Baseline perframe ms | Speed-up factor |"
	print "|---|---|---|---|---|"
	for (k = 1; k <= keys; k++) {
		split(order[k], part, SUBSEP)
		if (part[2] !~ / cached$/) {
			continue
		}
		other = part[1] SUBSEP substr(part[2], 1, length(part[2]) - length("cached")) "perframe"
		row(part[1], part[2] " / perframe", median(times[order[k], "branch"]), median(times[other, "baseline"]))
	}
	print ""
	printf("Left out: %d FAILED line(s), %d line(s) without a number in ms.\n", failed + 0, skipped + 0)
}
' "${1:--}"
