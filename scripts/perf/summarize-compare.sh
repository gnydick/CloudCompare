#!/usr/bin/env bash
# Summary table of a compare-with-upstream.sh log: the median 'ms' over the rounds, per cell, series and build.
#
# Use (Git Bash): scripts/perf/summarize-compare.sh [--internal] <log>     (or the log on stdin)
#   --internal: also the rows of the old drawing method on both builds (for us: a fairness check of the setup,
#               and the speed of the fallback path). Without it: only what a user gets (owner, 2026-12-01).
#
# Input lines: round=<n> build=<branch|baseline> bench=<name> object=<o> size=<s> n=<count> <series words> ... ms=<x> ...
#   The series is the two words after n=<count> (for example "static cached" or "moving perframe").
#   FAILED lines, and lines whose ms is not a number (n/a), are left out and counted.
# Output (Markdown):
#   Grouped by size (little, large), then object (cloud, mesh), then kind (static, dynamic). Each table: the same
#   path (per-frame on both) and what the user gets (our cached, upstream per-frame). Speed-up factor = upstream / ours.
set -euo pipefail

internal=0
if [ "${1:-}" = --internal ]; then
	internal=1
	shift
fi

gawk -v internal="$internal" '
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
function fmt_ms(x) {
	return (x == "" ? "-" : sprintf("%.2f", x))
}
function times_faster(ours, theirs) {
	return (ours != "" && theirs != "" && ours > 0) ? sprintf("%.1f", theirs / ours) : "-"
}
function commas(number,    text) {
	text = number ""
	while (text ~ /[0-9][0-9][0-9][0-9]/) {
		sub(/[0-9][0-9][0-9]($|,)/, ",&", text)
		sub(/^,/, "", text)
		gsub(/,,/, ",", text)
	}
	return text
}
function row(label, ours, theirs) {
	printf("| %s | %s | %s | %s |\n", label, fmt_ms(ours), fmt_ms(theirs), times_faster(ours, theirs))
}
END {
	sizeName["little"] = "Small objects"; sizeName["lot"] = "Big objects"
	objectName["cloud"] = "Point cloud"; objectName["mesh"] = "Mesh"
	unit["cloud"] = "points"; unit["mesh"] = "triangles"
	# the data of a "moving" cloud series does not change between frames: it is the static case
	kindWord["static", "cloud"] = "moving"; kindWord["static", "mesh"] = "static"
	kindWord["dynamic", "cloud"] = "";     kindWord["dynamic", "mesh"] = "dynamic"
	kindName["static"] = "Nothing in the object changes"
	kindName["dynamic"] = "One point moves before every picture"
	split("little lot", sizes, " "); split("cloud mesh", objects, " "); split("static dynamic", kinds, " ")
	print "## How to read this"
	print ""
	print "- The program draws the same object on the screen again and again. Each drawing is one picture."
	print "- **ms** (milliseconds) = how long one picture takes to draw. 1000 ms is one second. **Smaller is better.**"
	print "- Each ms number is the middle result of all the tries (one try per round)."
	print "- **Our version** = our CloudCompare. **Original** = CloudCompare without our changes."
	print "- **Times faster** = original ms divided by our ms. 2.0 means ours is twice as fast. Below 1.0 means ours is slower."
	print "- Our version keeps the object on the graphics card between pictures. The original sends it again for every picture."
	if (internal) {
		print "- **Old drawing method** (rows for us only): our version sending the object again for every picture, as the original does."
	}
	print "- The view stays still. Every object is drawn in full: nothing is left out to save time."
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
			printf("\n### %s (%s %s)\n", objectName[objects[oi]], commas(count), unit[objects[oi]])
			print ""
			print "| Situation | Our version (ms) | Original (ms) | Times faster |"
			print "|---|---|---|---|"
			for (ki = 1; ki <= 2; ki++) {
				w = kindWord[kinds[ki], objects[oi]]
				if (w == "") {
					printf("| %s | not measured yet | not measured yet | - |\n", kindName[kinds[ki]])
					continue
				}
				row(kindName[kinds[ki]], median(times[c SUBSEP w " cached", "branch"]), median(times[c SUBSEP w " perframe", "baseline"]))
				if (internal) {
					row(kindName[kinds[ki]] " (both: old drawing method)", median(times[c SUBSEP w " perframe", "branch"]), median(times[c SUBSEP w " perframe", "baseline"]))
				}
			}
			# what one data change costs the new method: the cached static series against the cached dynamic series
			print "\n#### How much a moving point slows down our version\n"
			ws = kindWord["static", objects[oi]]
			wd = kindWord["dynamic", objects[oi]]
			if (ws == "" || wd == "") {
				print "Not measured yet."
				continue
			}
			still = median(times[c SUBSEP ws " cached", "branch"])
			changed = median(times[c SUBSEP wd " cached", "branch"])
			print "| Situation | Our version (ms) |"
			print "|---|---|"
			printf("| Nothing changes | %s |\n", fmt_ms(still))
			printf("| One point moves before every picture | %s |\n", fmt_ms(changed))
			printf("| **Times slower** when a point moves | %s |\n", times_faster(still, changed))
		}
	}
	print ""
	printf("Not counted: %d run(s) that failed, %d result(s) with no time (the original cannot keep the object on the graphics card).\n", failed + 0, skipped + 0)
}
' "${1:--}"
