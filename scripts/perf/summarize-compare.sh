#!/usr/bin/env bash
# Summary table of a compare-with-upstream.sh log: the median 'ms' over the rounds, per cell, series and build.
#
# Use (Git Bash): scripts/perf/summarize-compare.sh <log>     (or the log on stdin)
#
# Input lines: round=<n> build=<branch|baseline> bench=<name> object=<o> size=<s> n=<count> <series words> ... ms=<x> ...
#   The series is the two words after n=<count> (for example "static cached" or "moving perframe").
#   FAILED lines, and lines whose ms is not a number (n/a), are left out and counted.
# Output (Markdown):
#   Grouped by size (little, large), then object (cloud, mesh), then kind (static, dynamic). Each table: the same
#   path (per-frame on both) and what the user gets (our cached, upstream per-frame). Speed-up factor = upstream / ours.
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
function row(label, b, a,    ratio) {
	ratio = (b != "" && a != "" && b > 0) ? sprintf("%.2f", a / b) : "-"
	printf("| %s | %s | %s | %s |\n", label, (b == "" ? "-" : sprintf("%.4f", b)), (a == "" ? "-" : sprintf("%.4f", a)), ratio)
}
END {
	sizeName["little"] = "Little data sets"; sizeName["lot"] = "Large data sets"
	objectName["cloud"] = "Cloud"; objectName["mesh"] = "Mesh"
	unit["cloud"] = "points"; unit["mesh"] = "triangles"
	# the data of a "moving" cloud series does not change between frames: it is the static case
	kindWord["static", "cloud"] = "moving"; kindWord["static", "mesh"] = "static"
	kindWord["dynamic", "cloud"] = "";     kindWord["dynamic", "mesh"] = "dynamic"
	kindName["static"] = "Static (the data does not change between frames)"
	kindName["dynamic"] = "Dynamic (one point moves before every frame, so a GPU copy must be updated)"
	split("little lot", sizes, " "); split("cloud mesh", objects, " "); split("static dynamic", kinds, " ")
	print "All times: median ms per frame over the rounds. Speed-up factor = upstream ms / our ms (above 1: ours is faster)."
	print "Every frame is drawn as a camera-moving frame, with decimation off. The view itself stays the same."
	for (si = 1; si <= 2; si++) {
		printf("\n## %s\n", sizeName[sizes[si]])
		for (oi = 1; oi <= 2; oi++) {
			c = ""
			for (k = 1; k <= keys; k++) {
				split(order[k], part, SUBSEP)
				split(part[1], f, " ")
				if (f[1] == objects[oi] && f[2] == sizes[si]) {
					c = part[1]
					count = f[3]
					break
				}
			}
			if (c == "") {
				continue
			}
			printf("\n### %s (%s %s)\n", objectName[objects[oi]], count, unit[objects[oi]])
			for (ki = 1; ki <= 2; ki++) {
				printf("\n#### %s\n\n", kindName[kinds[ki]])
				w = kindWord[kinds[ki], objects[oi]]
				if (w == "") {
					print "Not measured: the bench has no series of this kind for this object."
					continue
				}
				print "| Comparison | Ours ms | Upstream ms | Speed-up factor |"
				print "|---|---|---|---|"
				row("Same path: per-frame on both", median(times[c SUBSEP w " perframe", "branch"]), median(times[c SUBSEP w " perframe", "baseline"]))
				row("What the user gets: our cached, upstream per-frame", median(times[c SUBSEP w " cached", "branch"]), median(times[c SUBSEP w " perframe", "baseline"]))
			}
			# what one data change costs our cache: the cached static series against the cached dynamic series
			print "\n#### Cache impact (what one data change costs our cache)\n"
			ws = kindWord["static", objects[oi]]
			wd = kindWord["dynamic", objects[oi]]
			if (ws == "" || wd == "") {
				print "Not measured: the bench has no dynamic series for this object."
				continue
			}
			still = median(times[c SUBSEP ws " cached", "branch"])
			changed = median(times[c SUBSEP wd " cached", "branch"])
			print "| Case | Ours cached ms |"
			print "|---|---|"
			printf("| The data does not change | %s |\n", (still == "" ? "-" : sprintf("%.4f", still)))
			printf("| One point moves before every frame | %s |\n", (changed == "" ? "-" : sprintf("%.4f", changed)))
			printf("| Slowdown factor (changed / not changed) | %s |\n", (still != "" && changed != "" && still > 0) ? sprintf("%.2f", changed / still) : "-")
		}
	}
	print ""
	printf("Left out: %d FAILED line(s), %d line(s) without a number in ms.\n", failed + 0, skipped + 0)
}
' "${1:--}"
