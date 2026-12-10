// Сквозной тест использует те же кнопки и загрузчик WASM, что и обычный пользователь.
import { chromium } from 'playwright-core';
import assert from 'node:assert/strict';
import { mkdir, readFile } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const out = process.env.EVAC_SCREENSHOTS || fileURLToPath(new URL('../docs/screenshots/', import.meta.url));
await mkdir(out, { recursive: true });
const browser = await chromium.launch({
  ...(process.env.CHROME_BIN ? { executablePath: process.env.CHROME_BIN } : { channel: 'chrome' }),
  headless: true,
  args: ['--enable-unsafe-swiftshader', '--use-angle=swiftshader'],
});
try {
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 }, deviceScaleFactor: 1 });
  page.setDefaultTimeout(90000);
  const errors = [];
  page.on('pageerror', (e) => errors.push(e.message));
  page.on('console', (m) => {
    if (m.type() === 'error') errors.push(m.text());
  });
  const get = (id) => page.locator('#' + id),
    snap = (name) => page.screenshot({ path: path.join(out, name + '.png') });
  await page.goto(process.env.EVAC_URL || 'http://127.0.0.1:4173');
  await page.waitForFunction(() => document.querySelector('#status').textContent === 'Обычная жизнь', null, {
    timeout: 90000,
  });
  assert.equal(await get('floors').locator('button').count(), 8);
  assert.equal(await get('mapSize').textContent(), '80 × 80');
  await get('play').click();
  await page.waitForFunction(() => document.querySelector('#time').textContent !== '00:00');
  await get('play').click();
  await snap('life');
  await get('research').locator('summary').click();
  await get('stairs').click();
  await snap('stairs');
  const t = await get('time').textContent();
  await page.getByRole('button', { name: 'Этаж 6', exact: true }).click();
  assert.equal(await get('time').textContent(), t);
  await snap('tower');
  await page.getByRole('button', { name: 'Этаж 8', exact: true }).click();
  assert.equal(await get('time').textContent(), t);
  await snap('floor');
  await get('research').locator('summary').click();
  await get('eventButton').click();
  await get('eventType').selectOption('5');
  const center = await get('target').locator('option').filter({ hasText: '(40, 40)' }).getAttribute('value');
  await get('target').selectOption(center);
  await get('eventForm').locator('button.primary').click();
  await get('speed').click();
  await get('speed').click();
  await get('alarm').click();
  await page.waitForFunction(() => document.querySelector('#status').textContent === 'Эвакуация');
  await page.waitForFunction(
    () => document.querySelector('#roomTitle').textContent.includes('Вертолёт на площадке'),
    null,
    { timeout: 90000 },
  );
  await get('play').click();
  await snap('alarm');
  await get('research').locator('summary').click();
  await get('graph').click();
  await get('sight').click();
  await get('path').click();
  assert.ok(await get('inspector').isVisible());
  assert.match(await get('agentInfo').textContent(), /Агент/);
  await snap('inspector');
  await get('dismiss').click();
  await get('map').selectOption('0');
  assert.equal(await get('floors').locator('button').count(), 3);
  assert.equal(await get('mapSize').textContent(), '100 × 70');
  await page.getByRole('button', { name: 'Этаж 3', exact: true }).click();
  await get('map').selectOption('1');
  assert.equal(await get('mapSize').textContent(), '80 × 60');
  assert.equal(await get('floors').locator('button').count(), 4);
  await get('mode').selectOption('0');
  await get('reset').click();
  assert.equal(await get('time').textContent(), '00:00');
  await get('options').click();
  await get('employees').fill('100');
  await get('visitors').fill('80');
  await get('form').locator('button.primary').click();
  assert.ok(await page.locator('.formerror').textContent());
  await get('employees').fill('35');
  await get('visitors').fill('35');
  await get('people').fill('20');
  await get('form').locator('button.primary').click();
  await get('mode').selectOption('2');
  await get('alarm').click();
  await page.waitForFunction(() => document.querySelector('#time').textContent >= '00:03');
  await get('play').click();
  const buttons = get('comparison').locator('button');
  assert.equal(await buttons.count(), 2);
  const time = await get('time').textContent();
  await buttons.nth(1).click();
  assert.equal(await get('time').textContent(), time);
  await snap('comparison');
  if (!(await get('research').evaluate((panel) => panel.open)))
    await get('research').locator('summary').click();
  await get('density').click();
  await get('heat').click();
  await get('visits').click();
  await get('exitFlow').click();
  await get('search').click();
  assert.match(await get('layerLegend').textContent(), /Плотность|плотность/u);
  await snap('layers');
  await get('singleStep').click();
  await get('eventLog').click();
  assert.ok(await get('logDialog').isVisible());
  assert.match(await get('logList').textContent(), /Тревога/u);
  await get('closeLog').click();
  const download = page.waitForEvent('download');
  await get('csv').click();
  const csv = await readFile(await (await download).path(), 'utf8');
  assert.match(csv, /Reactive,20,/);
  assert.match(csv, /Frontier,20,/);
  const rows = csv.trim().split('\n');
  assert.equal(rows.length, 3);
  assert.equal(rows[1].split(',')[14], rows[2].split(',')[14]);
  const batches = await page.evaluate(async () => {
    const { default: init } = await import('/wasm/engine.mjs');
    const wasm = await init(),
      a = new wasm.Session(),
      b = new wasm.Session();
    const check = (result) => {
      if (!result.ok) throw Object.assign(new Error(result.message), { code: result.code });
      return result.value;
    };
    try {
      const noScene = a.csv();
      if (noScene.ok || typeof noScene.code !== 'number' || !noScene.message)
        throw Error('WASM не вернул типизированную ошибку пустой сессии.');
      for (const session of [a, b]) {
        check(session.reset(1, 2, 10, 7, 30, 30, 40, 4, 120, true, 200, 8, 100, 0, 65, 240, 2, 3));
        const outOfRange = session.step(-1);
        if (outOfRange.ok || typeof outOfRange.code !== 'number' || outOfRange.code === noScene.code)
          throw Error('Ошибки состояния и диапазона должны различаться.');
        check(session.step(25));
        if (check(session.snapshot(0)).tick !== 0) throw Error('На паузе изменилось время.');
        check(session.play(true));
        check(session.alarm());
      }
      const geometry = check(a.geometry());
      if (!geometry.signs.length || 'arrows' in geometry) throw Error('Ожидались физические указатели.');
      check(a.watch(0, 0));
      check(a.layers(0, 0));
      const target = check(a.eventTargets(10, 0))[0][0];
      for (const session of [a, b]) {
        check(session.incident(10, target, 2, 3, 120, 10));
        check(session.incident(11, target, 2, 3, 120, 80));
      }
      const original = check(a.snapshot(0));
      if (!(original.people instanceof Float64Array) || original.people.length !== 10 * original.peopleStride)
        throw Error('Неверный формат снимка.');
      const saved = Array.from(original.people);
      check(a.step(20));
      if (!check(a.snapshot(0)).dark[0] || !check(a.snapshot(1)).dark[0]) throw Error('Свет не выключился в обоих прогонах.');
      check(a.step(80));
      if (check(a.snapshot(0)).dark[0]) throw Error('Освещение не восстановилось.');
      if (!check(a.inspect(0, 0, 0)).history.length) throw Error('Не записана траектория агента.');
      for (let i = 0; i < 20; i++) check(b.step(5));
      if (JSON.stringify(original.people) !== JSON.stringify(new Float64Array(saved)))
        throw Error('Следующий такт изменил уже полученный снимок.');
      return [0, 1].every(
        (mode) => JSON.stringify(check(a.snapshot(mode))) === JSON.stringify(check(b.snapshot(mode))),
      );
    } finally {
      a.delete();
      b.delete();
    }
  });
  assert.equal(batches, true);
  assert.deepEqual(errors, []);
  console.log('WASM, 3 карты, этажи, пауза, тревога, события, инспектор, валидация, A/B и CSV — пройдено.');
} finally {
  await browser.close();
}
