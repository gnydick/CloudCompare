// Tests of the tier runner (tier.mjs): a run that tests nothing must refuse, a normal run must pass,
// and only a run of the heavy tests has CC_TEST_LARGE_GL=1 (#309).
//
//   node --test scripts/tests/tier.test.mjs
//
// Each case runs a copy of tier.mjs in a temporary project folder (tier.mjs finds its project from its
// own location), so the real build/ is never changed. The cmake and Qt paths of the fixture come from the
// real test build (build/CMakeCache.txt): the cases need that build configured.

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const realCache = resolve(here, '..', '..', 'build', 'CMakeCache.txt');

function realCacheValue(key) {
  assert.ok(existsSync(realCache), `these tests need the test build (${realCache}). Fix: cmake --preset win-release`);
  const line = readFileSync(realCache, 'utf8').split(/\r?\n/).find((l) => l.startsWith(`${key}:`));
  assert.ok(line, `${key} not in ${realCache}. Fix: cmake --preset win-release`);
  return line.slice(line.indexOf('=') + 1);
}

// A project folder with tier.mjs, one component (qCC_db), and a build folder as the options say:
//   cache: 'none' (no CMakeCache.txt), 'ON' or 'OFF' (the value of BUILD_TESTING)
//   tests: true = the component registers one test that passes (Plain)
//   heavy: 'none' (no heavy test), 'pass' or 'fail' = the component also registers the test Heavy, labelled heavy
//   plainFails: true = Plain fails
//   folder: false = the build has no folder for the component (the component was not configured)
// Plain and Heavy write their name and the value of CC_TEST_LARGE_GL to root/ran.log (see ran()).
function project(t, { cache, tests, heavy = 'none', plainFails = false, folder = true }) {
  const root = mkdtempSync(join(tmpdir(), 'tier-test-'));
  t.after(() => rmSync(root, { recursive: true, force: true }));
  mkdirSync(join(root, 'scripts', 'tests'), { recursive: true });
  copyFileSync(join(here, 'tier.mjs'), join(root, 'scripts', 'tests', 'tier.mjs'));
  mkdirSync(join(root, '.claude', 'machinery'), { recursive: true });
  writeFileSync(join(root, '.claude', 'machinery', 'config.json'), JSON.stringify({ components: { qCC_db: 'libs/qCC_db' } }));
  if (cache !== 'none') {
    const cmake = realCacheValue('CMAKE_COMMAND');
    const component = join(root, 'build', 'libs', 'qCC_db');
    mkdirSync(folder ? component : join(root, 'build'), { recursive: true });
    writeFileSync(join(root, 'build', 'CMakeCache.txt'), [
      `BUILD_TESTING:BOOL=${cache}`,
      `CMAKE_COMMAND:INTERNAL=${cmake}`,
      `CMAKE_PREFIX_PATH:UNINITIALIZED=${realCacheValue('CMAKE_PREFIX_PATH')}`,
      '',
    ].join('\n'));
    writeFileSync(join(root, 'build', 'CTestTestfile.cmake'), 'subdirs("libs/qCC_db")\n');
    const probe = join(root, 'probe.mjs');
    writeFileSync(probe, [
      "import { appendFileSync } from 'node:fs';",
      'const [name, log, outcome] = process.argv.slice(2);',
      "appendFileSync(log, `${name} ${process.env.CC_TEST_LARGE_GL ?? 'unset'}\\n`);",
      "process.exit(outcome === 'fail' ? 1 : 0);",
      '',
    ].join('\n'));
    const log = join(root, 'ran.log');
    const probeTest = (name, outcome) => `add_test([=[${name}]=] [=[${process.execPath}]=] [=[${probe}]=] ${name} [=[${log}]=] ${outcome})\n`;
    let testfile = tests ? probeTest('Plain', plainFails ? 'fail' : 'pass') : '';
    if (heavy !== 'none') testfile += probeTest('Heavy', heavy) + 'set_tests_properties([=[Heavy]=] PROPERTIES LABELS "heavy")\n';
    if (folder) writeFileSync(join(component, 'CTestTestfile.cmake'), testfile);
  }
  return root;
}

// The lines the probe tests wrote, in run order: "<name> <CC_TEST_LARGE_GL or unset>"
function ran(root) {
  const log = join(root, 'ran.log');
  return existsSync(log) ? readFileSync(log, 'utf8').split('\n').filter(Boolean) : [];
}

// env: variables added to this process's environment for the tier run
function tier(root, args, env = {}) {
  const r = spawnSync(process.execPath, [join(root, 'scripts', 'tests', 'tier.mjs'), ...args], { encoding: 'utf8', env: { ...process.env, ...env } });
  assert.equal(r.error, undefined);
  return r;
}

const fixBuild = /Fix: cmake --preset win-release/;

test('fast refuses when there is no test build', (t) => {
  const r = tier(project(t, { cache: 'none', tests: false }), ['fast', 'qCC_db']);
  assert.equal(r.status, 2, r.stdout + r.stderr);
  assert.match(r.stderr, /no test build/);
  assert.match(r.stderr, fixBuild);
});

test('fast refuses when BUILD_TESTING is not ON', (t) => {
  const r = tier(project(t, { cache: 'OFF', tests: false }), ['fast', 'qCC_db']);
  assert.equal(r.status, 2, r.stdout + r.stderr);
  assert.match(r.stderr, /BUILD_TESTING=OFF/);
  assert.match(r.stderr, fixBuild);
});

test('merge refuses when BUILD_TESTING is not ON', (t) => {
  const r = tier(project(t, { cache: 'OFF', tests: false }), ['merge']);
  assert.equal(r.status, 2, r.stdout + r.stderr);
  assert.match(r.stderr, /BUILD_TESTING=OFF/);
  assert.match(r.stderr, fixBuild);
});

test('merge fails when the test build has no test', (t) => {
  const r = tier(project(t, { cache: 'ON', tests: false }), ['merge']);
  assert.notEqual(r.status, 0, r.stdout + r.stderr);
  assert.match(r.stdout + r.stderr, /No tests were found/);
  // the run without the label heavy finds no test and fails; an empty heavy run passes (owner, 2026-12-15)
  assert.match(r.stdout, /test_tier: 1 of 2 test runs failed \(merge\)/);
});

// #309: a merge to master runs the heavy tests opted in; a build with no heavy test passes (owner, 2026-12-15:
// "don't fail if there are no heavy tests")
test('merge passes when the test build has no heavy test', (t) => {
  const root = project(t, { cache: 'ON', tests: true });
  const r = tier(root, ['merge']);
  assert.equal(r.status, 0, r.stdout + r.stderr);
  assert.deepEqual(ran(root), ['Plain unset']);
  assert.match(r.stdout, /test_tier: 0 of 2 test runs failed \(merge\)/);
});

test('merge runs the tests without the label heavy, then the heavy tests with CC_TEST_LARGE_GL=1', (t) => {
  const root = project(t, { cache: 'ON', tests: true, heavy: 'pass' });
  const r = tier(root, ['merge']);
  assert.equal(r.status, 0, r.stdout + r.stderr);
  assert.deepEqual(ran(root), ['Plain unset', 'Heavy 1']);
  assert.match(r.stdout, /test_tier: 0 of 2 test runs failed \(merge\)/);
});

test('merge fails when a heavy test fails', (t) => {
  const root = project(t, { cache: 'ON', tests: true, heavy: 'fail' });
  const r = tier(root, ['merge']);
  assert.notEqual(r.status, 0, r.stdout + r.stderr);
  assert.deepEqual(ran(root), ['Plain unset', 'Heavy 1']);
  assert.match(r.stdout, /test_tier: 1 of 2 test runs failed \(merge\)/);
});

test('merge fails when a test without the label heavy fails, and still runs the heavy tests', (t) => {
  const root = project(t, { cache: 'ON', tests: true, plainFails: true, heavy: 'pass' });
  const r = tier(root, ['merge']);
  assert.notEqual(r.status, 0, r.stdout + r.stderr);
  assert.deepEqual(ran(root), ['Plain unset', 'Heavy 1']);
  assert.match(r.stdout, /test_tier: 1 of 2 test runs failed \(merge\)/);
});

test('merge does not pass an inherited CC_TEST_LARGE_GL=1 to the tests without the label heavy', (t) => {
  const root = project(t, { cache: 'ON', tests: true, heavy: 'pass' });
  const r = tier(root, ['merge'], { CC_TEST_LARGE_GL: '1' });
  assert.equal(r.status, 0, r.stdout + r.stderr);
  assert.deepEqual(ran(root), ['Plain unset', 'Heavy 1']);
});

test('heavy runs only the heavy tests, with CC_TEST_LARGE_GL=1', (t) => {
  const root = project(t, { cache: 'ON', tests: true, heavy: 'pass' });
  const r = tier(root, ['heavy']);
  assert.equal(r.status, 0, r.stdout + r.stderr);
  assert.deepEqual(ran(root), ['Heavy 1']);
  assert.match(r.stdout, /test_tier: 0 of 1 test runs failed \(heavy\)/);
});

test('heavy passes when the test build has no heavy test', (t) => {
  const root = project(t, { cache: 'ON', tests: true });
  const r = tier(root, ['heavy']);
  assert.equal(r.status, 0, r.stdout + r.stderr);
  assert.deepEqual(ran(root), []);
  assert.match(r.stdout, /test_tier: 0 of 1 test runs failed \(heavy\)/);
});

test('fast never runs a heavy test, and never passes CC_TEST_LARGE_GL=1 on', (t) => {
  const root = project(t, { cache: 'ON', tests: true, heavy: 'pass' });
  const r = tier(root, ['fast', 'qCC_db'], { CC_TEST_LARGE_GL: '1' });
  assert.equal(r.status, 0, r.stdout + r.stderr);
  assert.deepEqual(ran(root), ['Plain unset']);
});

test('fast refuses when the build folder of a component is missing', (t) => {
  const root = project(t, { cache: 'ON', tests: false, folder: false });
  const r = tier(root, ['fast', 'qCC_db']);
  assert.equal(r.status, 2, r.stdout + r.stderr);
  assert.match(r.stderr, /component qCC_db is not in the test build/);
  assert.ok(r.stderr.includes(join(root, 'build', 'libs', 'qCC_db')), r.stderr);
  assert.match(r.stderr, fixBuild);
});

// Positive controls: the refusals above do not fire on a build that has a test
test('fast passes when the component has a test that passes', (t) => {
  const r = tier(project(t, { cache: 'ON', tests: true }), ['fast', 'qCC_db']);
  assert.equal(r.status, 0, r.stdout + r.stderr);
  assert.match(r.stdout, /test_tier: 0 of 1 component test runs failed \(fast\)/);
});

test('merge passes when the test build has a test and a heavy test that pass', (t) => {
  const r = tier(project(t, { cache: 'ON', tests: true, heavy: 'pass' }), ['merge']);
  assert.equal(r.status, 0, r.stdout + r.stderr);
  assert.match(r.stdout, /test_tier: 0 of 2 test runs failed \(merge\)/);
});

test('fast passes with no run when the component is built and has no test', (t) => {
  const r = tier(project(t, { cache: 'ON', tests: false }), ['fast', 'qCC_db']);
  assert.equal(r.status, 0, r.stdout + r.stderr);
  assert.match(r.stdout, /test_tier: 0 of 0 component test runs failed \(fast\)/);
});
