#!/usr/bin/env bash
# Summary table of a compare-with-upstream.sh log: the median 'ms' over the rounds, per cell, series and build.
#
# Use (Git Bash): scripts/perf/summarize-compare.sh [--internal] <log>     (or the log on stdin)
#   --internal: also the rows of the old drawing method on both builds (for us: a fairness check of the setup,
#               and the speed of the fallback path). Without it: only what a user gets (owner, 2026-12-01).
#
# Input lines: round=<n> build=<branch|baseline> bench=<name> [scenario=<s>] object=<o> size=<s> n=<count> <series words> ... ms=<x> ...
#   The series is the two words after n=<count>: "<scenario> <cached|perframe>" (for example "orbit cached").
#   An old log (no scenario=) has "static ..." and "moving ...": both are read as the scenario view.
#   The "dynamic" series (one point moved before every frame) is left out: nobody edits that way (owner, 2026-12-01).
#   FAILED lines, and lines whose ms is not a number (n/a), are left out and counted.
#   warmupSettled=0 on a line (#204): the bench could not get a steady speed before it timed that result. The result
#   stays in the median; its table cell gets the mark "(not steady)", and the last line counts such results.
#   A line without warmupSettled= (a mesh line, a bench without the warm-up) had no warm-up: it can get no mark, so
#   "How to read this" names each version and object whose results had none ("no warm-up yet; its speed may not be steady").
#   order=<random|scan> on a cloud line: the order of its points. A line without it is read as random (the order of a
#   bench without the option). A row whose two versions drew different orders gets a "*" and a note under its table.
#   A cloud "Switch colors" line: ms is the time of a picture that switches (msSwitch=); msStill= is not in the tables.
# Output (Markdown):
#   Grouped by size (little, large), then object (cloud, mesh); one row per scenario ("Situation"), in plain words:
#   what the user gets (our cached, upstream per-frame). Speed-up factor = upstream / ours.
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
	build = ""; object = ""; size = ""; n = ""; series = ""; ms = ""; settled = ""; pointOrder = ""
	for (i = 1; i <= NF; i++) {
		if ($i ~ /^build=/) build = value($i)
		else if ($i ~ /^object=/) object = value($i)
		else if ($i ~ /^size=/) size = value($i)
		else if ($i ~ /^n=/) { n = value($i); series = $(i + 1) " " $(i + 2) }
		else if ($i ~ /^ms=/) ms = value($i)
		else if ($i ~ /^warmupSettled=/) settled = value($i)
		else if ($i ~ /^order=/) pointOrder = value($i)
	}
	if (object == "obj" || series == "" ) {
		next
	}
	split(series, word, " ")
	if (word[1] == "dynamic" || word[1] == "table") {
		# not a real-world situation (owner, 2026-12-01)
		next
	}
	if (word[1] == "static" || word[1] == "moving") {
		# an old log, before scenario=: the view of the object
		series = "view " word[2]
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
	if (pointOrder != "") {
		orderOf[key, build] = pointOrder
	}
	if (settled == "") {
		noWarmUp[build, object]++
	}
	if (settled == "0") {
		unsteady[key, build]++
		unsteadyTotal++
	}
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
function mark(key, build) {
	return ((key, build) in unsteady) ? " (not steady)" : ""
}
# the order of the points of a series: a line that does not name it comes from a bench that makes random order only
function order_of(key, build) {
	return ((key, build) in orderOf) ? orderOf[key, build] : "random"
}
# one table row: the medians of two series (each one a key and a build)
function row(label, oursKey, oursBuild, theirsKey, theirsBuild,    ours, theirs) {
	ours = median(times[oursKey, oursBuild])
	theirs = median(times[theirsKey, theirsBuild])
	if (ours != "" && theirs != "" && order_of(oursKey, oursBuild) != order_of(theirsKey, theirsBuild)) {
		# not the same object on both sides: say so at the row
		label = label " *"
		differentOrders = sprintf("ours in %s order, the original in %s order", order_of(oursKey, oursBuild), order_of(theirsKey, theirsBuild))
	}
	printf("| %s | %s%s | %s%s | %s |\n", label, fmt_ms(ours), mark(oursKey, oursBuild), fmt_ms(theirs), mark(theirsKey, theirsBuild), times_faster(ours, theirs))
}
END {
	sizeName["little"] = "Small objects"; sizeName["lot"] = "Big objects"
	objectName["cloud"] = "Point cloud"; objectName["mesh"] = "Mesh"
	unit["cloud"] = "points"; unit["mesh"] = "triangles"
	# one row per scenario (a real user action), in this order. Only real-world situations go in the report (owner,
	# 2026-12-01): the one-moved-point series of the bench is dropped when the log is read
	split("view orbit zoom colors cut", kinds, " ")
	kindName["view"] = "Just look at it"
	kindName["orbit"] = "Turn around it"
	kindName["zoom"] = "Zoom in close"
	kindName["colors"] = "Switch colors"
	kindName["cut"] = "Cut part away"
	split("little lot", sizes, " "); split("cloud mesh", objects, " ")
	print "## How to read this"
	print ""
	print "- The program draws the same object on the screen again and again. Each drawing is one picture."
	print "- Each picture is 1920 x 1080 dots, the size of a big screen. The object sits in the middle."
	print "- Each version uses its own normal settings, the ones you get when you start it."
	print "- **ms** (milliseconds) = how long one picture takes to draw. 1000 ms is one second. **Smaller is better.**"
	print "- Each ms number is the middle result of all the tries (one try per round)."
	print "- **Our version** = our CloudCompare. **Original** = CloudCompare without our changes."
	print "- **Times faster** = original ms divided by our ms. 2.0 means ours is twice as fast. Below 1.0 means ours is slower."
	print "- Our version keeps the object on the graphics card between pictures. The original sends it again for every picture."
	print "- Our version also skips the parts that are off the screen. That is its normal setting."
	if (internal) {
		print "- **Old drawing method** (rows for us only): our version sending the object again for every picture, as the original does."
	}
	print "- Warm-up: before it measures, a version draws some pictures without measuring, until the speed is steady."
	print "  - A graphics card that saves power starts slow and speeds up. Without a warm-up, a number can be too slow."
	print "  - **(not steady)** next to a number: there was a warm-up, but the speed was still changing. Do not trust that number much."
	split("branch baseline", builds, " ")
	buildName["branch"] = "Our version"; buildName["baseline"] = "Original"
	objectWord["cloud"] = "point clouds"; objectWord["mesh"] = "meshes"
	for (bi = 1; bi <= 2; bi++) {
		for (oi = 1; oi <= 2; oi++) {
			if ((builds[bi], objects[oi]) in noWarmUp) {
				printf("  - %s, %s: no warm-up yet; its speed may not be steady. (%d result(s).)%s\n", buildName[builds[bi]], objectWord[objects[oi]], noWarmUp[builds[bi], objects[oi]], builds[bi] == "baseline" ? " A too-slow Original number makes \"Times faster\" too big." : "")
				anyNoWarmUp = 1
			}
		}
	}
	if (!anyNoWarmUp) {
		print "  - Every result here had a warm-up."
	}
	print "- Nothing is thinned out to save time: every part on the screen is drawn."
	print "- The situations:"
	print "  - **Just look at it**: the whole object is on the screen. Nothing changes."
	print "  - **Turn around it**: the camera goes once around the object."
	print "  - **Zoom in close**: you see the middle of the object, four times bigger."
	print "  - **Switch colors**: the colors change to another set of values. The time is for a picture with a change."
	print "  - **Cut part away**: before each picture, one half of the object is hidden, then the other half."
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
			differentOrders = ""
			print "| Situation | Our version (ms) | Original (ms) | Times faster |"
			print "|---|---|---|---|"
			for (ki = 1; ki in kinds; ki++) {
				w = kinds[ki]
				if (!((c SUBSEP w " cached") in seen) && !((c SUBSEP w " perframe") in seen)) {
					# not in this log (an old log has the view only)
					continue
				}
				row(kindName[kinds[ki]], c SUBSEP w " cached", "branch", c SUBSEP w " perframe", "baseline")
				if (internal) {
					row(kindName[kinds[ki]] " (both: old drawing method)", c SUBSEP w " perframe", "branch", c SUBSEP w " perframe", "baseline")
				}
			}
			if (differentOrders != "") {
				print ""
				printf("%s* Not the same object on both sides: %s.%s", "\\", differentOrders, "\n")
				print "  - Scan order: points that are neighbours in space are neighbours in the file, as a scanner writes them."
				print "  - Random order: the points are mixed up."
				print "  - Our version can skip the parts off the screen only with scan order. So this row is not a fair like-for-like test."
			}
		}
	}
	print ""
	printf("Not counted: %d run(s) that failed, %d result(s) with no time (the original cannot keep the object on the graphics card).\n", failed + 0, skipped + 0)
	printf("Not steady: %d result(s) were measured while the speed was still changing.\n", unsteadyTotal + 0)
	noWarmUpTotal = 0
	for (k in noWarmUp) {
		noWarmUpTotal += noWarmUp[k]
	}
	printf("No warm-up: %d result(s) were measured with no warm-up; nothing checked that their speed was steady.\n", noWarmUpTotal)
}
' "${1:--}"
