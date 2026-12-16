#!/usr/bin/env node
// Test tiers of this project, run by the machinery git hooks (.claude/machinery/config.json).
//
//   node scripts/tests/tier.mjs fast <component>...  the tests of those components without the label merge or heavy
//   node scripts/tests/tier.mjs merge                every test of the test build without the label heavy, then the heavy tests
//   node scripts/tests/tier.mjs heavy                the tests labelled heavy
//
// Tier declaration: a CTest label (LABELS merge or LABELS heavy; no label = fast). Owner, 2026-12-02:
// "Just keep all tests to run on commit": every test without a label runs at each commit of its component.
// Owner, 2026-12-15 (#309), on when the 4 GiB GPU tests run: "merge to master". These tests carry the label heavy
// (TestLargeBufferDraw, TestCloudLargeBuffer): they run in the merge tier (the push hook) and the heavy tier,
// never at commit. Only a heavy run has CC_TEST_LARGE_GL=1 (runHeavyTests); every other run has it removed.
// Component names come from the "components" key of .claude/machinery/config.json (name=path-prefix);
// the tests of a component are the ones that CMake registers under build/<path-prefix>.
// The test build is the preset win-release (build/). Nothing here builds, and nothing checks that the build
// is current: build first, then commit (owner, 2026-12-03: "Revert the freshness tests to upstream").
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

// The one ctest run of every tier. CC_TEST_LARGE_GL is never inherited: only runHeavyTests sets it, so no run
// but a heavy one opts a test into its 4 GiB GPU work
function runCTest(args, largeGL = false) {
  const env = { ...process.env, CC_TEST_REQUIRE_GL: '1', PATH: testPath() };
  delete env.Path; // Windows keeps PATH as "Path": one key only
  for (const key of Object.keys(env)) if (key.toUpperCase() === 'CC_TEST_LARGE_GL') delete env[key];
  if (largeGL) env.CC_TEST_LARGE_GL = '1';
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
  for (const name of readdirSync(dir)) {
    const p = join(dir, name);
    if (name === 'CTestTestfile.cmake' && /^add_test\(/m.test(readFileSync(p, 'utf8'))) return true;
    if (statSync(p).isDirectory() && hasTests(p)) return true;
  }
  return false;
}

// The build folder of each named component. A component with no folder in the test build is refused:
// its tests cannot run, so the tier would pass with that component not tested (owner, 2026-12-02)
function componentBuildDirs(names) {
  const known = components();
  const dirs = names.map((name) => {
    const prefix = known.get(name);
    if (prefix === undefined) fail(`tier: unknown component "${name}" (known: ${[...known.keys()].join(', ')})`);
    return { name, dir: join(build, prefix) };
  });
  const missing = dirs.filter(({ dir }) => !existsSync(dir));
  if (missing.length) {
    fail([
      ...missing.map(({ name, dir }) => `tier: component ${name} is not in the test build (no folder ${dir}): none of its tests can run`),
      'Fix: cmake --preset win-release (with the option that builds the component ON), then cmake --build --preset win-release',
    ].join('\n'));
  }
  return dirs;
}

function fastTier(names) {
  if (!names.length) fail('tier: fast needs at least one component name');
  let failed = 0;
  let ran = 0;
  for (const { name, dir } of componentBuildDirs(names)) {
    if (!hasTests(dir)) { say(`fast_tier: component ${name} has no tests in ${dir}`); continue; }
    ++ran;
    if (runCTest(['--test-dir', dir, '-LE', 'merge|heavy']) !== 0) ++failed;
  }
  say(`test_tier: ${failed} of ${ran} component test runs failed (fast)`);
  return failed ? 1 : 0;
}

// The tests without the label heavy, of the whole test build. No test found is a failure
const runLightTests = () => runCTest(['--test-dir', build, '-LE', 'heavy', '--no-tests=error']);

// The tests labelled heavy, of the whole test build, opted in with CC_TEST_LARGE_GL=1 (#309). No test found passes
// (owner, 2026-12-15: "don't fail if there are no heavy tests")
const runHeavyTests = () => runCTest(['--test-dir', build, '-L', 'heavy', '--no-tests=ignore'], true);

// A whole-build tier: its ctest runs in order, each run even when an earlier one failed; any failure fails the tier
function wholeBuildTier(name, runs) {
  const failed = runs.filter((run) => run() !== 0).length;
  say(`test_tier: ${failed} of ${runs.length} test runs failed (${name})`);
  return failed ? 1 : 0;
}

// Each mode states whether it runs tests; the ones that do are refused on a build without tests
const modes = {
  fast: { runsTests: true, run: (names) => fastTier(names) },
  merge: { runsTests: true, run: () => wholeBuildTier('merge', [runLightTests, runHeavyTests]) },
  heavy: { runsTests: true, run: () => wholeBuildTier('heavy', [runHeavyTests]) },
};

const [modeName, ...rest] = process.argv.slice(2);
const mode = Object.hasOwn(modes, modeName ?? '') ? modes[modeName] : undefined;
if (!mode) fail('tier: usage: node scripts/tests/tier.mjs fast <component>... | merge | heavy');
if (mode.runsTests) requireTestingOn();
process.exit(mode.run(rest));
