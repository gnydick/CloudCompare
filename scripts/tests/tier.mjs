#!/usr/bin/env node
// Test tiers of this project, run by the machinery git hooks (.claude/machinery/config.json).
//
//   node scripts/tests/tier.mjs check-fresh          refuse when the test build (build/) is out of date
//   node scripts/tests/tier.mjs fast <component>...  the tests of those components without the label merge or heavy
//   node scripts/tests/tier.mjs merge                every test of the test build
//   node scripts/tests/tier.mjs heavy                the tests labelled heavy
//
// Tier declaration: a CTest label (LABELS merge or LABELS heavy; no label = fast). Owner, 2026-12-02:
// "Just keep all tests to run on commit": no test carries a label, so fast runs every test of a touched component.
// Component names come from the "components" key of .claude/machinery/config.json (name=path-prefix);
// the tests of a component are the ones that CMake registers under build/<path-prefix>.
// The test build is the preset win-release (build/). Nothing here builds: build first, then commit.
// Owner decisions, 2026-12-02: push wait at most 5 min; the earlier 30 s commit limit was replaced by
// "keep all tests to run on commit" (a qCC_db commit runs about 2 minutes of tests).

import { spawnSync } from 'node:child_process';
import { existsSync, readFileSync, readdirSync, statSync } from 'node:fs';
import { join, resolve, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const build = join(root, 'build');
const say = (line) => process.stdout.write(`${line}\n`);
const fail = (line) => { process.stderr.write(`${line}\n`); process.exit(2); };

function cmakeCacheValue(key) {
  const cache = join(build, 'CMakeCache.txt');
  if (!existsSync(cache)) {
    fail(`tier: no test build at ${build} (CMakeCache.txt missing). Fix: cmake --preset win-release, then cmake --build --preset win-release`);
  }
  const line = readFileSync(cache, 'utf8').split(/\r?\n/).find((l) => l.startsWith(`${key}:`));
  return line ? line.slice(line.indexOf('=') + 1) : '';
}

// A tier that runs tests needs a build that has them: with BUILD_TESTING off, ctest finds no test and
// exits 0, so the tier would pass with nothing tested
function requireTestingOn() {
  const value = cmakeCacheValue('BUILD_TESTING');
  if (!/^(ON|1|TRUE|YES|Y)$/i.test(value)) {
    fail(`tier: the build at ${build} has no tests (BUILD_TESTING=${value || 'not set'} in CMakeCache.txt). Fix: cmake --preset win-release (it sets BUILD_TESTING=ON), then cmake --build --preset win-release`);
  }
}

// ctest sits next to the cmake that configured the test build (never a ctest found on PATH)
function ctestPath() {
  const cmake = cmakeCacheValue('CMAKE_COMMAND');
  const ctest = cmake ? join(dirname(cmake), 'ctest.exe') : '';
  if (!ctest || !existsSync(ctest)) {
    fail(`tier: ctest not found next to CMAKE_COMMAND (${cmake || 'not in CMakeCache.txt'}). Fix: cmake --preset win-release`);
  }
  return ctest;
}

// The test executables need build/bin and the Qt of the build first on PATH (another Qt on PATH,
// for example MiKTeX's, makes them exit with 0xC0000139)
function testPath() {
  const qtBins = cmakeCacheValue('CMAKE_PREFIX_PATH')
    .split(';')
    .map((p) => join(p, 'bin'))
    .filter((p) => existsSync(join(p, 'Qt6Core.dll')));
  if (!qtBins.length) fail('tier: no Qt bin folder (with Qt6Core.dll) in CMAKE_PREFIX_PATH of the test build. Fix: cmake --preset win-release');
  return [join(build, 'bin'), ...qtBins, process.env.PATH ?? ''].join(';');
}

function runCTest(args) {
  const env = { ...process.env, CC_TEST_REQUIRE_GL: '1', PATH: testPath() };
  delete env.Path; // Windows keeps PATH as "Path": one key only
  const r = spawnSync(ctestPath(), ['--output-on-failure', ...args], { cwd: build, env, stdio: 'inherit' });
  if (r.error) fail(`tier: ctest did not start: ${r.error.message}`);
  return r.status ?? 1;
}

function components() {
  const config = JSON.parse(readFileSync(join(root, '.claude', 'machinery', 'config.json'), 'utf8'));
  const list = config.components;
  if (!list) fail('tier: no "components" in .claude/machinery/config.json. Fix: /machinery:setup tiers');
  const entries = Array.isArray(list) ? list : Object.entries(list).map(([k, v]) => `${k}=${v}`);
  return new Map(entries.map((e) => { const i = e.indexOf('='); return [e.slice(0, i), e.slice(i + 1)]; }));
}

function hasTests(dir) {
  if (!existsSync(dir)) return false;
  for (const name of readdirSync(dir)) {
    const p = join(dir, name);
    if (name === 'CTestTestfile.cmake' && /^add_test\(/m.test(readFileSync(p, 'utf8'))) return true;
    if (statSync(p).isDirectory() && hasTests(p)) return true;
  }
  return false;
}

// Out of date: ninja would run a step other than the known deploy failure of the two applications (#39)
function checkFresh() {
  const ninja = cmakeCacheValue('CMAKE_MAKE_PROGRAM');
  if (!ninja || !existsSync(ninja)) fail(`tier: ninja not found (CMAKE_MAKE_PROGRAM=${ninja}). Fix: cmake --preset win-release`);
  const r = spawnSync(ninja, ['-C', build, '-n'], { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 }); // a very stale build lists many steps
  if (r.error || r.status !== 0) fail(`tier: "ninja -n" failed in ${build}: ${r.error?.message ?? r.stderr}`);
  const steps = r.stdout.split(/\r?\n/).filter((l) => /^\[\d+\/\d+\]/.test(l));
  // the deploy failure of the two applications (#39), and the version stamp that runs at every build
  const known = /bin[\\/](CloudCompare|ccViewer)\.exe\b|touch_nocreate .*qCC\/ccApplication\.cpp/;
  const pending = steps.filter((l) => !known.test(l));
  say(`build_fresh: ${pending.length} of ${steps.length} pending build steps outside the known deploy step (must be 0)`);
  if (pending.length) {
    for (const l of pending.slice(0, 5)) say(`  ${l}`);
    fail('tier: the test build is out of date. Fix: cmake --build --preset win-release (in the MSVC environment), then commit again');
  }
  return 0;
}

function fastTier(names) {
  if (!names.length) fail('tier: fast needs at least one component name');
  const known = components();
  let failed = 0;
  let ran = 0;
  for (const name of names) {
    const prefix = known.get(name);
    if (prefix === undefined) fail(`tier: unknown component "${name}" (known: ${[...known.keys()].join(', ')})`);
    const dir = join(build, prefix);
    if (!existsSync(dir)) { say(`fast_tier: component ${name} is not in the test build (no folder ${dir}): none of its tests ran`); continue; }
    if (!hasTests(dir)) { say(`fast_tier: component ${name} has no tests in ${dir}`); continue; }
    ++ran;
    if (runCTest(['--test-dir', dir, '-LE', 'merge|heavy']) !== 0) ++failed;
  }
  say(`test_tier: ${failed} of ${ran} component test runs failed (fast)`);
  return failed ? 1 : 0;
}

// A whole-build tier: one ctest run. noTests: what ctest does when it finds no test (error | ignore)
function wholeBuildTier(name, noTests, args) {
  const status = runCTest(['--test-dir', build, ...args, `--no-tests=${noTests}`]);
  say(`test_tier: ${status ? 1 : 0} of 1 test runs failed (${name})`);
  return status;
}

// Each mode states whether it runs tests; the ones that do are refused on a build without tests
const modes = {
  'check-fresh': { runsTests: false, run: () => checkFresh() },
  fast: { runsTests: true, run: (names) => fastTier(names) },
  merge: { runsTests: true, run: () => wholeBuildTier('merge', 'error', []) },
  // no test carries the label heavy yet: an empty heavy tier is not a failure
  heavy: { runsTests: true, run: () => wholeBuildTier('heavy', 'ignore', ['-L', 'heavy']) },
};

const [modeName, ...rest] = process.argv.slice(2);
const mode = Object.hasOwn(modes, modeName ?? '') ? modes[modeName] : undefined;
if (!mode) fail('tier: usage: node scripts/tests/tier.mjs check-fresh | fast <component>... | merge | heavy');
if (mode.runsTests) requireTestingOn();
process.exit(mode.run(rest));
