// Сквозной тест использует те же кнопки и загрузчик WASM, что и обычный пользователь.
import { chromium } from 'playwright-core';
import assert from 'node:assert/strict';
import { mkdir, readFile } from 'node:fs/promises';
import path from 'node:path';

const out = process.env.EVAC_SCREENSHOTS;
if (out) await mkdir(out, { recursive: true });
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
  const get = (id) => page.locator('#' + id);
  const snap = async (name) => {
    if (out) await page.screenshot({ path: path.join(out, name + '.png') });
  };
  await page.goto(process.env.EVAC_URL || 'http://127.0.0.1:4173');
  await page.waitForFunction(() => document.querySelector('#status').textContent === 'Обычная жизнь', null, {
    timeout: 90000,
  });
  assert.equal(await get('floors').locator('button').count(), 9);
  assert.deepEqual(await page.locator('.choice select').evaluateAll(nodes => nodes.map(n => n.id)), ['map', 'strategy']);
  assert.equal(await page.locator('.choice button').count(), 0);
  assert.equal(await get('strategy').inputValue(), 'cognitive');
  assert.deepEqual(await get('strategy').locator('option').evaluateAll(options => options.map(o => o.value)),
    ['cognitive', 'reactive']);
  assert.equal(await get('research').locator('summary').textContent(), 'Информация');
  assert.equal(await get('mapSize').textContent(), '80 × 80');
  assert.equal(await get('vision').inputValue(), '24');
  assert.equal(await get('vision').getAttribute('max'), '36');
  assert.equal(await get('fov').inputValue(), '190');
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
  const center = await get('target').locator('option').first().getAttribute('value');
  await get('target').selectOption(center);
  await get('eventForm').locator('button.primary').click();
  await page.getByRole('button', { name: 'Этаж 9', exact: true }).click();
  assert.match(await get('roomTitle').textContent(), /Вертолётная площадка/u);
  assert.equal(await get('onFloor').textContent(), '0');
  await snap('roof');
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
  await page.getByRole('button', { name: 'Этаж 8', exact: true }).click();
  await get('research').locator('summary').click();
  await get('graph').click();
  await get('sight').click();
  await get('path').click();
  assert.ok(await get('inspector').isVisible());
  assert.match(await get('agentInfo').textContent(), /Агент/);
  assert.match(await get('agentInfo').textContent(), /Распознавание ×\d\.\d{2}/u);
  await snap('inspector');
  await get('dismiss').click();
  await get('map').selectOption('0');
  assert.equal(await get('floors').locator('button').count(), 3);
  assert.equal(await get('mapSize').textContent(), '100 × 70');
  await page.getByRole('button', { name: 'Этаж 3', exact: true }).click();
  await get('research').locator('summary').click();
  await get('map').selectOption('1');
  assert.equal(await get('mapSize').textContent(), '80 × 60');
  assert.deepEqual(await get('floors').locator('button').allTextContents(), ['1', '0', '−1', '−2', '−3']);
  for (const floor of ['−3', '−2', '−1', '0', '1']) {
    const level = page.getByRole('button', { name: 'Этаж ' + floor, exact: true });
    await level.click();
    assert.equal(await level.getAttribute('aria-pressed'), 'true');
    assert.equal(await get('time').textContent(), '00:00');
    assert.match(await get('roomTitle').textContent(), floor === '1' ? /Входная будка/u : /Технический уровень/u);
    if (floor === '−1') await snap('bunker-cut');
    if (floor === '1') await snap('bunker-entrance');
  }
  await page.getByRole('button', { name: 'Этаж −1', exact: true }).click();
  if (!(await get('research').evaluate((panel) => panel.open))) await get('research').locator('summary').click();
  await get('search').click();
  await get('alarm').click();
  await page.waitForFunction(() => document.querySelector('#scores p'));
  await get('play').click();
  await get('scores').locator('summary').click();
  assert.match(await get('agentInfo').textContent(), /Затраты.*путь.*дым/u);
  if (!(await get('stats').evaluate((panel) => panel.open))) await get('stats').locator('summary').click();
  await get('memory').click();
  assert.equal(await get('planTitle').textContent(), 'Память агента');
  await snap('cognitive');
  await get('memory').click();
  await get('dismiss').click();
  await get('search').click();
  await get('research').locator('summary').click();
  await get('reset').click();
  assert.equal(await get('time').textContent(), '00:00');
  await get('options').click();
  await get('share-0').fill('100');
  await get('share-1').fill('80');
  await get('form').locator('button.primary').click();
  assert.ok(await page.locator('.formerror').textContent());
  await get('share-0').fill('35');
  await get('share-1').fill('35');
  await get('profileFile').setInputFiles({
    name: 'profiles.txt', mimeType: 'text/plain',
    buffer: Buffer.from('a 0 1 0 0 100 0 A\nb 0 0 0 0 100 0 B\nc 0 0 1 5 100 0 C\nguides 100 1 0 0 95 1 Гиды'),
  });
  await get('share-3').waitFor();
  assert.equal(await get('share-3').inputValue(), '100');
  await get('people').fill('20');
  await get('form').locator('button.primary').click();
  await get('alarm').click();
  await page.waitForFunction(() => document.querySelector('#time').textContent >= '00:03');
  await get('play').click();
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
  const rows = csv.trim().split('\n');
  assert.equal(rows.length, 2);
  assert.equal(rows[1].split(',').length, rows[0].split(',').length);
  assert.match(rows[1], /,Cognitive,20,/);
  assert.match(rows[1], /guides:100:20:/);
  const layoutInfo = await get('layoutInfo').textContent();
  await get('strategy').selectOption('reactive');
  assert.equal(await get('time').textContent(), '00:00');
  assert.equal(await get('layoutInfo').textContent(), layoutInfo);
  await get('alarm').click();
  await page.waitForFunction(() => document.querySelector('#time').textContent >= '00:01');
  await get('play').click();
  const reactiveDownload = page.waitForEvent('download');
  await get('csv').click();
  const data = (await readFile(await (await reactiveDownload).path(), 'utf8')).trim().split('\n');
  assert.equal(data.length, 2);
  assert.equal(data[1].split(',')[2], 'Reactive');
  assert.ok(Number(data[1].split(',')[data[0].split(',').indexOf('tick')]) >= 10);
  await get('strategy').selectOption('cognitive');
  await get('reset').click();
  assert.equal(await get('time').textContent(), '00:00');
  if (!(await get('research').evaluate((panel) => panel.open))) await get('research').locator('summary').click();
  assert.match(await get('layoutInfo').textContent(), /Seed 42.*помещений [1-9]/u);
  await get('regenerate').click();
  assert.match(await get('layoutInfo').textContent(), /Seed 43.*лестниц [1-3]/u);
  assert.equal(await page.getByRole('button', { name: 'Этаж −1', exact: true }).getAttribute('aria-pressed'), 'true');
  assert.equal(await get('time').textContent(), '00:00');

  await page.setViewportSize({ width: 360, height: 800 });
  const overviewCanvas = get('overview').locator('canvas');
  assert.ok(await overviewCanvas.isHidden());
  await get('map').selectOption('2');
  await get('strategy').selectOption('reactive');
  const mobileFloor = page.getByRole('button', { name: 'Этаж 6', exact: true });
  await mobileFloor.click();
  assert.equal(await mobileFloor.getAttribute('aria-pressed'), 'true');
  const [map, strategy, choice] = await Promise.all([
    get('map').boundingBox(), get('strategy').boundingBox(), page.locator('.choice').boundingBox(),
  ]);
  assert.ok(map.x >= choice.x && map.x + map.width <= strategy.x &&
    strategy.x + strategy.width <= choice.x + choice.width && choice.x + choice.width <= 360);
  await page.setViewportSize({ width: 1440, height: 900 });
  assert.ok(await overviewCanvas.isVisible());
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
        check(session.reset({ map: 1, people: 10, seed: 7, shares: [30, 30, 40], selfish: 40, vision: 4, fov: 120,
          ticks: 200, 'incident-probability': 65, 'incident-interval': 240, 'incident-scale': 3 }));
        const outOfRange = session.step(-1);
        if (outOfRange.ok || typeof outOfRange.code !== 'number' || outOfRange.code === noScene.code)
          throw Error('Ошибки состояния и диапазона должны различаться.');
        check(session.step(25));
        if (check(session.snapshot()).tick !== 0) throw Error('На паузе изменилось время.');
        check(session.play(true));
        check(session.alarm());
      }
      for (let id = 0; id < 10; id++) {
        const left = check(a.inspect(id, 0)), right = check(b.inspect(id, 0));
        for (const key of ['radius', 'angle', 'recognition', 'speed'])
          if (!Number.isFinite(left[key]) || left[key] !== right[key]) throw Error('Разные профили при повторном запуске');
        if (left.sightRange !== left.radius) throw Error('Неверная дальность при нормальном освещении.');
      }
      const geometry = check(a.geometry());
      if (!geometry.roomCount || !geometry.portals.length || !geometry.fixtures.length ||
          !geometry.landmarks.some((sign) => sign.kind === 1) || geometry.topology !== check(b.geometry()).topology)
        throw Error('Несогласованный манифест процедурной планировки.');
      if (geometry.exitBoards.length !== 1 || 'signs' in geometry || 'arrows' in geometry)
        throw Error('Бункер должен иметь одну табличку над наружным выходом.');
      if (geometry.levels.map(({ number }) => number).join() !== '-3,-2,-1,0,1')
        throw Error('Некорректные уровни бункера.');
      for (const board of geometry.exitBoards)
        if (geometry.tiles[board] !== 9) throw Error('Табличка размещена вне выхода.');
      check(a.watch(0));
      check(a.layers(0));
      const target = check(a.eventTargets(10, 0))[0][0];
      for (const session of [a, b]) {
        check(session.incident(10, target, 2, 3, 120, 10));
        check(session.incident(11, target, 2, 3, 120, 80));
      }
      const original = check(a.snapshot());
      if (!(original.people instanceof Float64Array) || original.people.length !== 10 * original.peopleStride)
        throw Error('Неверный формат снимка.');
      const saved = Array.from(original.people);
      check(a.step(20));
      if (!check(a.snapshot()).dark[0] || check(b.snapshot()).dark[0]) throw Error('Нарушена независимость прогонов.');
      for (let id = 0; id < 10; id++) {
        const info = check(a.inspect(id, 0));
        if (info.dark && info.radius > 1 && info.sightRange >= info.radius)
          throw Error('Сектор взгляда не уменьшился в темноте.');
      }
      check(a.step(80));
      if (check(a.snapshot()).dark[0]) throw Error('Освещение не восстановилось.');
      if (!check(a.inspect(0, 0)).history.length) throw Error('Не записана траектория агента.');
      for (let i = 0; i < 20; i++) check(b.step(5));
      if (JSON.stringify(original.people) !== JSON.stringify(new Float64Array(saved)))
        throw Error('Следующий такт изменил уже полученный снимок.');
      return JSON.stringify(check(a.snapshot())) === JSON.stringify(check(b.snapshot()));
    } finally {
      a.delete();
      b.delete();
    }
  });
  assert.equal(batches, true);
  const crossings = await page.evaluate(async () => {
    const { default: init } = await import('/wasm/engine.mjs');
    const { Session } = await init();
    const sim = new Session();
    function check(result) {
      if (!result.ok) throw Error(result.message);
      return result.value;
    }
    try {
      const observed = [];
      for (const [map, from, to] of [[1, 3, 4], [2, 7, 8]]) {
        check(sim.reset({ map, people: 40, shares: [100, 0, 0], selfish: 0, vision: 6, fov: 120,
          hazards: false, ticks: 1400, capacity: 1 }));
        const { levels, tiles, width, height } = check(sim.geometry());
        const at = levels[to].height, below = levels[from].height;
        if (map === 2) {
          if (levels[to].number !== 9 || levels[to].role !== 3 ||
              tiles.slice(0, to * width * height).some((tile) => tile === 10 || tile === 18))
            throw Error('Посадочная зона вынесена за пределы крыши.');
          if (check(sim.eventTargets(3, to)).length !== 15)
            throw Error('Цели происшествий должны совпадать с клетками посадки.');
        }
        check(sim.play(true));
        check(sim.alarm());
        let crossed = false, rescued = false, boarded = false;
        for (let tick = 0; tick < 1400 && !(crossed && rescued && (map === 1 || boarded)); tick += 4) {
          check(sim.step(4));
          const snap = check(sim.snapshot());
          if (snap.passengers > 1) throw Error('Вертолёт превысил вместимость.');
          rescued ||= snap.evacuated > 0;
          boarded ||= snap.passengers === 1;
          for (let i = 0; i < snap.people.length; i += snap.peopleStride) {
            const [id, , , elevation, , , , , , lower, upper] = snap.people.subarray(i, i + snap.peopleStride);
            if (lower !== from || upper !== to) continue;
            if (elevation < below || elevation > at) throw Error('Координата агента вне лестничного марша.');
            if (!crossed && elevation > below && elevation < at) {
              const info = check(sim.inspect(id, to));
              if (info.route[0][2] !== from) throw Error('Инспектор и координаты марша расходятся.');
              crossed = true;
            }
          }
        }
        observed.push(crossed && rescued && (map === 1 || boarded));
      }
      return observed;
    } finally {
      sim.delete();
    }
  });
  assert.deepEqual(crossings, [true, true], 'Марши 0 → 1 и 8 → 9, посадка и ограничение вместимости');
  assert.deepEqual(errors, []);
  console.log('WASM, 3 карты, этажи, пауза, тревога, события, инспектор, валидация, воспроизводимость и CSV — пройдено.');
} finally {
  await browser.close();
}
