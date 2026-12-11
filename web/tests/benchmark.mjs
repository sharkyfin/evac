// Run on a blank document on the app origin so that rendering does not enter the timing.
import { chromium } from 'playwright-core';
import assert from 'node:assert/strict';
import { readFile, writeFile } from 'node:fs/promises';

// EVAC exports a header and one row of comma-free fields for a single run.
function simulationResult(csv) {
  const rows = csv.trim().split(/\r?\n/);
  assert.equal(rows.length, 2);
  const [names, values] = rows.map(row => row.split(','));
  assert.equal(values.length, names.length);
  return names.flatMap((name, i) =>
    name === 'cpu_time_ms' || name === 'search_cpu_ms' ? [] : [[name, values[i]]]);
}

const [output, reference] = process.argv.slice(2);
if (!output) throw Error('npm --prefix web run benchmark -- <browser.csv> [native.csv]');
const expected = reference && simulationResult(await readFile(reference, 'utf8'));
const browser = await chromium.launch(process.env.CHROME_BIN ? { executablePath: process.env.CHROME_BIN } : { channel: 'chrome' });
try {
  const page = await browser.newPage();
  const url = process.env.EVAC_URL || 'http://127.0.0.1:4173';
  await page.goto(url + '/wasm/engine.mjs');
  const data = await page.evaluate(async () => {
    const { default: createEngine } = await import('/wasm/engine.mjs');
    const check = (r) => {
      if (!r.ok) throw Error(r.message);
      return r.value;
    };
    const results = [];
    for (const seed of [7, 42, 11]) {
      const wasm = await createEngine();
      const session = new wasm.Session();
      try {
        check(session.reset(1, 100, seed, 35, 35, 30, 24, 190, true, 240, 8, 100, 65, 240, 2, 3, 'cognitive'));
        check(session.play(true));
        const start = performance.now();
        for (let i = 0; i < 4; ++i) check(session.step(60));
        const elapsed = performance.now() - start;
        const { tick, evacuated } = check(session.snapshot());
        results.push([seed, tick, evacuated, elapsed.toFixed(2), session.memoryBytes()]);
      } finally {
        session.delete();
      }
    }
    const wasm = await createEngine();
    const s = new wasm.Session();
    check(s.reset(1, 20, 11, 0, 0, 30, 24, 190, true, 360, 8, 100, 65, 240, 2, 3, 'cognitive'));
    check(s.watch(0));
    check(s.play(true));
    for (let i = 0; i < 6; ++i) check(s.step(60));
    const details = check(s.inspect(0, 0));
    if (!details.choices.length || details.choices.length > 4) throw Error('Missing decision trace');
    for (const [, , score, , goal, gain, floor, fresh, travel, smoke, queue, stale, failure, change] of details.choices)
      if (score !== goal + gain + floor + fresh - travel - smoke - queue - stale - failure - change) throw Error('Utility mismatch');
    const csv = check(s.csv());
    s.delete();
    return { results, csv };
  });
  console.log('seed,tick,evacuated,wall_ms,wasm_heap_bytes');
  for (const row of data.results) console.log(row.join(','));
  await writeFile(output, data.csv);
  if (expected) assert.deepEqual(simulationResult(data.csv), expected);
} finally {
  await browser.close();
}
