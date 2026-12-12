import './style.css';
import { Scenery } from './scenery.js';
import { FloorRole, floorLabel } from './levels.js';
const $ = (id) => document.getElementById(id);
const room = ['Палатное отделение', 'Технический уровень', 'Офисный уровень'];
const states = [
  'Отдых',
  'Сидит',
  'Исследует',
  'Следует к цели',
  'Ожидает',
  'Вытеснение',
  'На площадке',
  'Эвакуирован',
];
const reasons = [
  'Обычная жизнь',
  'Маршрут к выходу',
  'Локальный шаг',
  'Граница наблюдения',
  'Осмотр',
  'Конфликт',
  'Толчок',
  'Посадка',
  'Возврат по памяти',
  'Выход из комнаты',
  'Лестничный переход',
  'Ожидание доступного пути',
  'Реакция на тревогу',
  'Ожидание рейса',
  'Осмотр завершён',
  'Подход к ориентиру',
  'Ищет проход к видимому выходу',
];
const flags = {
  graph: false, sight: false, cone: false, memory: false, path: false, history: false, search: false,
  density: false, heat: false, visits: false, exitFlow: false,
};
const agentLayers = ['sight', 'cone', 'memory', 'path', 'history', 'search'];
const telemetryLayers = ['heat', 'visits', 'exitFlow'];
const incidentFields = [
  ['incidentProbability', 'Вероятность за интервал, %', 85, 0, 100],
  ['incidentInterval', 'Интервал, такты', 160, 40, 36000],
  ['incidentIntensity', 'Интенсивность дыма', 2, 1, 3],
  ['incidentScale', 'Масштаб зоны и волн', 3, 1, 5],
];
const fields = [
  ['seed', 'Seed', 42, 0, 2147483647],
  ['people', 'Люди', 200, 1, 2147483647],
  ['employees', 'Сотрудники, %', 35, 0, 100],
  ['visitors', 'Посетители, %', 35, 0, 100],
  ['selfish', 'Доля эгоистов, %', 30, 0, 100],
  ['limit', 'Лимит, такты по 0,1 с', 6000, 1, 36000],
  ['capacity', 'Мест в вертолёте', 8, 1, 2147483647],
  ['speedPercent', 'Темп ходьбы, %', 100, 50, 150],
];
function createFields({ vision, fov, maximumVision, strategies, strategy }) {
  for (const { key, label } of strategies) $('strategy').add(new Option(label, key));
  $('strategy').value = strategy;
  fields.push(['vision', 'Базовая дальность, м', vision, 1, maximumVision],
              ['fov', 'Базовый угол, °', fov, 45, 360]);
  for (const [id, title, value, min, max] of [...fields, ...incidentFields]) {
    const label = document.createElement('label'),
      input = document.createElement('input');
    label.textContent = title;
    Object.assign(input, { id, type: 'number', min, max, value, required: true });
    label.append(input);
    (id.startsWith('incident') ? $('incidentFields') : document.querySelector('.fields')).append(label);
  }
}
const read = (id) => Number($(id).value);
let engine,
  scene,
  b,
  level = 4,
  playing = false,
  rate = 1,
  selected = null,
  detail = null,
  activeConfig;
let latest,
  series = [],
  acc = 0,
  snapshotSpan = 1,
  last = 0;
let layerCache = null;
function unwrap(result) {
  if (!result.ok) throw Object.assign(new Error(result.message), { code: result.code });
  return result.value;
}
function showError(err) {
  $('error').hidden = false;
  $('error').textContent = err.message;
  console.error(err);
}
function setPlaying(active) {
  unwrap(engine.play(active));
  if (!active) acc = 1;
  playing = active;
  scene.setPlaybackResolution(playing && rate === 4);
  $('play').textContent = active ? 'Ⅱ' : '▶';
}
function clearSelection() {
  if (selected !== null) unwrap(engine.watch(-1));
  selected = detail = null;
  $('inspector').hidden = true;
}

function switchFloor(f) {
  level = f;
  if (!flags.history || selected === null) clearSelection();
  scene.selectFloor(level);
  for (const btn of $('floors').children)
    btn.setAttribute('aria-pressed', String(+btn.value === level));
  $('roomTitle').textContent = {
    [FloorRole.Entrance]: 'Входная будка',
    [FloorRole.Roof]: 'Вертолётная площадка',
  }[b.levels[level].role] ?? room[b.map];
  refreshView(true);
}
function readSettings() {
  return {
    ...Object.fromEntries([...fields, ...incidentFields].map(([id]) => [id, read(id)])),
    hazards: $('hazards').checked,
    strategy: $('strategy').value,
  };
}
function resetSimulation(cfg) {
  const selectedMap = read('map');
  const changeMap = !b || b.map !== selectedMap;
  const changeGeometry = changeMap || b.seed !== cfg.seed;
  unwrap(
    engine.reset(
      selectedMap,
      cfg.people,
      cfg.seed,
      cfg.employees,
      cfg.visitors,
      cfg.selfish,
      cfg.vision,
      cfg.fov,
      cfg.hazards,
      cfg.limit,
      cfg.capacity,
      cfg.speedPercent,
      cfg.incidentProbability,
      cfg.incidentInterval,
      cfg.incidentIntensity,
      cfg.incidentScale,
      cfg.strategy,
    ),
  );
  selected = detail = null;
  layerCache = null;
  activeConfig = { ...cfg };
  if (changeGeometry) {
    b = unwrap(engine.geometry());
    scene.reset(b);

    const floors = $('floors');
    floors.replaceChildren();
    for (let f = b.floors - 1; f >= 0; --f) {
      const button = document.createElement('button');
      const label = floorLabel(b.levels[f]);
      button.textContent = label;
      button.value = f;
      button.setAttribute('aria-label', 'Этаж ' + label);
      button.onclick = () => switchFloor(f);
      floors.append(button);
    }
    $('mapSize').textContent = b.width + ' × ' + b.height;
    $('layoutInfo').textContent = `Seed ${b.seed} · помещений ${b.rooms.length} · лестниц ${b.wells.length} · предметов ${b.fixtures.length}`;
  } else scene.clearActors();
  setPlaying(false);
  $('error').hidden = true;
  acc = 0;
  series = [];
  if (changeMap) {
    const entrance = b.levels.findIndex(({ role }) => role === FloorRole.Entrance);
    level = entrance >= 0 ? entrance : b.map === 2 ? 4 : 0;
  }
  switchFloor(level);
}
function clearCanvas(el) {
  const w = Math.max(1, Math.round(el.clientWidth * 2)),
    h = Math.max(1, Math.round(el.clientHeight * 2));
  if (el.width !== w) el.width = w;
  if (el.height !== h) el.height = h;
  const ctx = el.getContext('2d');
  ctx.clearRect(0, 0, w, h);
  return [ctx, w, h];
}
function drawPersonalMap(ctx, agent) {
  const offset = level * b.width * b.height;
  const visible = new Set(agent.visible.filter(([, , f]) => f === level).map(([x, y]) => offset + y * b.width + x));
  function paint(cells, color) {
    ctx.fillStyle = color;
    for (const index of cells) {
      if (!flags.memory && !visible.has(index)) continue;
      ctx.fillRect(index % b.width, Math.floor((index - offset) / b.width), 1, 1);
    }
  }
  paint(agent.known, '#43505d');
  paint(visible, '#639491');
  paint(agent.knownStairs, '#9399d2');
  paint(agent.knownExits, '#a5e79a');
  paint(agent.knownRisk, '#f69260');
  const [x, y, f] = agent.route[0];
  if (f === level) {
    ctx.fillStyle = '#fff';
    ctx.fillRect(x, y, 1, 1);
  }
}
function drawFloorMap(s) {
  const [ctx, w, h] = clearCanvas($('mini')),
    { left, top, right, bottom } = b.levels[level],
    scale = Math.min((w - 8) / (right - left), (h - 5) / (bottom - top));
  ctx.save();
  ctx.translate((w - scale * (left + right)) / 2, (h - scale * (top + bottom)) / 2);
  ctx.scale(scale, scale);
  const personal = detail && (flags.memory || flags.sight);
  $('planTitle').textContent = personal ? (flags.memory ? 'Память агента' : 'Поле зрения') : 'План этажа';
  if (personal) {
    drawPersonalMap(ctx, detail);
    ctx.restore();
    return;
  }
  const colors = [
    '#525c68',
    '#a7a4b3',
    '#9daab3',
    '#8a8177',
    '#9aaea8',
    '#928c7a',
    '#738979',
    '#ab9b88',
    '#9399d2',
    '#a5e79a',
    '#ccaf61',
    '#bedda3',
    '#b49477',
    '#ae9779',
    '#829099',
    '#303b47',
    '#d2b778',
    null,
    '#677985',
    '#72918b',
    '#677e77',
    '#7c9091',
  ];
  for (let i = 0; i < b.width * b.height; i++) {
    const tile = b.tiles[level * b.width * b.height + i];
    if (tile === 17) continue;
    ctx.fillStyle = colors[tile];
    ctx.fillRect(i % b.width, (i / b.width) | 0, 1, 1);
  }
  for (const [id, x, y, , , , , , , lower, upper] of s.people)
    if (lower === level || upper === level) {
      ctx.fillStyle = id === selected ? '#fff' : '#c3ef95';
      ctx.fillRect(x + 0.1, y + 0.1, 0.82, 0.82);
    }
  for (const [x, y, f, t] of s.hazards)
    if (f === level) {
      ctx.fillStyle = t === 2 ? '#f69260' : '#ba8274';
      ctx.fillRect(x, y, 1, 1);
    }
  ctx.restore();
}
function drawEvacuationChart() {
  const [ctx, w, h] = clearCanvas($('chart'));
  ctx.strokeStyle = '#38414c';
  ctx.lineWidth = 1;
  for (let i = 0; i < 3; i++) {
    ctx.beginPath();
    ctx.moveTo(0, 3 + (i * (h - 6)) / 2);
    ctx.lineTo(w, 3 + (i * (h - 6)) / 2);
    ctx.stroke();
  }
  const end = Math.max(100, series.at(-1)?.[0] ?? 0);
  ctx.beginPath();
  ctx.strokeStyle = '#c9ef9a';
  ctx.lineWidth = 3;
  series.forEach(([tick, evacuated], i) => {
    const x = (tick / end) * w;
    const y = h - 3 - (evacuated / activeConfig.people) * (h - 6);
    if (i) ctx.lineTo(x, y);
    else ctx.moveTo(x, y);
  });
  ctx.stroke();
}
const goals = ['Нет цели', 'Выход', 'Обход к выходу', 'Отход от дыма', 'Чтение знака', 'Проход через дверь',
  'Лестница', 'Знакомый путь', 'Разведка', 'Возврат к развилке', 'Осмотр', 'Ожидание'];
const outcomes = ['Ещё нет', 'Достигнута', 'Ветвь исчерпана', 'Временно закрыта', 'Устарела', 'Смена цели',
  'Возврат с марша', 'Вытеснение'];
const causes = ['Начало поиска', 'Завершение плана', 'Новые сведения', 'Путь перекрыт', 'Изменение риска',
  'Очередь', 'Повтор ветви', 'Нет продвижения', null, 'Вытеснение', 'Изменение связности'];
const branches = ['Новая', 'Исследуется', 'Исчерпана', 'Закрыта', 'Неопределённая'];
function decisionInfo(k) {
  const row = ([kind, at, score, age, goal, gain, floor, fresh, travel, smoke, queue, stale, failure, change]) =>
    `<p>${goals[kind]} · #${at} · U ${score}<br><small>Цель ${goal} · информация ${gain} · этаж ${floor} · новизна ${fresh}<br>` +
    `Затраты · путь ${travel}, дым ${smoke}, очередь ${queue}, давность ${stale}, неудачи ${failure}, смена ${change}<br>` +
    `${age < 0 ? 'Нет наблюдения' : 'Давность при выборе ' + (age / 10).toFixed(1) + ' с'}</small></p>`;
  const detail = k.choices.length
    ? `<details id="scores" ${$('scores')?.open ? 'open' : ''}><summary>Оценки на такте ${k.searchTick}</summary>` +
      `${k.choices.map(row).join('')}</details>` : '<small>Оценки появятся при следующем поиске</small>';
  return `<section class="decision"><b>${goals[k.intent]}${k.target === undefined ? '' : ' · #' + k.target} · U ${k.utility}</b>` +
    `<span>${causes[k.cause]} · с такта ${k.since}<br>Последний исход · ${outcomes[k.outcome]}</span>` +
    (k.branch === undefined ? '' : `<small>Ветвь · ${branches[k.branch]} · попыток ${k.attempts} · новых фактов ${k.gained}</small>`) +
    `<small>Продвижение · такт ${k.progress} · повторов ${k.loops}</small>${detail}</section>`;
}
function inspectAgent(id, redraw = true) {
  if (selected !== id) unwrap(engine.watch(id));
  selected = id;
  detail = unwrap(engine.inspect(id, level));
  $('inspector').hidden = false;
  const k = detail;
  const goal = k.route.length > 1 ? k.route.at(-1) : null;
  const place = ['Место не определено', 'В комнате', 'В дверном проёме', 'В коридоре', 'На пересечении',
    'В холле', 'У подъёма', 'У спуска', 'На марше'][k.place];
  const role = ['Сотрудник', 'Посетитель', 'Незнакомец'][k.role];
  const source = ['Неизвестен', 'Прочитан', 'Выведен по переходу', 'Знакомая планировка'][k.levelSource];
  const signs = k.readSigns.slice(-3).map((id) => {
    const sign = b.landmarks[id];
    return sign.kind === 0 ? (sign.street ? 'Выход на улицу' : 'Выход')
      : (sign.kind === 2 ? 'Крыша ' : 'Этаж ') + floorLabel(sign) +
        (sign.streetReference === undefined ? '' : ' · улица ' + sign.streetReference);
  });
  $('agentInfo').innerHTML = [
    `<strong>Агент ${id + 1}</strong>`,
    `${role} · ${(k.speed / 100).toFixed(2)} м/с`,
    `Эгоизм ${k.selfish}% · ${states[k.state]}`,
    `Обзор ${k.sightRange} м · ${k.angle}°${k.dark ? " · темно" : ""}${k.smoke ? " · дым " + k.smoke + "/3" : ""}`,
    `Распознавание ×${(k.recognition / 100).toFixed(2)}`,
    `${place} · ${reasons[k.reason]}`,
    k.choices ? decisionInfo(k) : '',
    k.firstStair >= 0 ? `Замечена лестница · ${(k.firstStair / 10).toFixed(1)} с` : '',
    k.firstExit >= 0 ? `Замечен выход · ${(k.firstExit / 10).toFixed(1)} с` : '',
    k.goalReached >= 0 ? `Первая цель достигнута за ${(k.goalReached / 10).toFixed(1)} с от старта` : '',
    `Видит: ${k.visible.length} · помнит на этаже: ${k.known.length}`,
    k.levelBelief === undefined ? 'Предполагаемый этаж неизвестен'
      : `Предполагаемый этаж ${floorLabel({ number: k.levelBelief })} · ${source}, уверенность ${k.levelConfidence}%`,
    `Относительный уровень ${k.relative} · улица ${k.streetBelief ?? 1} (${k.streetBelief === undefined ? 'гипотеза' : k.streetSource === 1 ? 'прочитано' : 'по памяти'}, ${k.streetConfidence}%)`,
    signs.length ? `Прочитал: ${signs.join(', ')}` : '',
    `Новые сведения · такт ${k.lastFact}`,
    `Известные клетки выхода: ${k.exits} · повторных посещений: ${k.revisits}`,
    goal ? `До текущей цели · переходов ${k.route.length - 1} · этаж ${floorLabel(b.levels[goal[2]])}, (${goal[0]}, ${goal[1]})`
      : 'Маршрут пока не выбран',
    k.replannedAt >= 0 ? `Перепланирование на такте ${k.replannedAt}` : '',
    k.blockedTicks ? `В заторе · ${k.blockedTicks} такт.` : '',
    flags.history && k.history.length < 2 ? 'След появится после перехода в следующую клетку' : '',
    k.searchTick >= 0 ? `${k.searchKind} · ${k.searchCount} вершин, такт ${k.searchTick}` : 'Поиск ещё не записан',
  ].filter(Boolean).join('<br>');
  if (redraw) redrawLayers(true);
}
function readSnapshot() {
  const snapshot = unwrap(engine.snapshot());
  const { people, peopleStride, tick, evacuated } = snapshot;
  snapshot.people = Array.from({ length: people.length / peopleStride }, (_, i) =>
    people.subarray(i * peopleStride, (i + 1) * peopleStride),
  );
  if (series.at(-1)?.[0] !== tick) series.push([tick, evacuated]);
  return snapshot;
}

function updateRunStatistics(snapshot) {
  if (b.levels[level].role === FloorRole.Roof)
    $('roomTitle').textContent = snapshot.helicopter
      ? `Вертолёт на площадке · ${snapshot.capacity} мест`
      : `Вертолётная площадка · увезено последним рейсом: ${snapshot.passengers}`;
  const seconds = Math.floor(snapshot.tick / 10);
  $('time').textContent =
    String(Math.floor(seconds / 60)).padStart(2, '0') + ':' + String(seconds % 60).padStart(2, '0');
  $('status').textContent = snapshot.complete ? 'Прогон завершён' : snapshot.alarm ? 'Эвакуация' : 'Обычная жизнь';
  $('status').classList.toggle('alarm', snapshot.alarm);
  $('rescued').textContent = snapshot.evacuated;
  $('of').textContent = 'из ' + snapshot.total;
  const percent = Math.round(snapshot.fraction * 100) + '%';
  $('percent').textContent = percent;
  $('progress').style.width = percent;
  $('moving').textContent = snapshot.moving;
  $('stranded').textContent = snapshot.stranded;
  $('onFloor').textContent = snapshot.floors[level];
  $('waiting').textContent = snapshot.waiting;
  $('conflicts').textContent = snapshot.conflicts;
  $('pushes').textContent = snapshot.pushes;
  $('chartUnit').textContent = 'чел. · 0–' + Math.max(10, snapshot.tick / 10).toFixed(0) + ' с';
}

function readTelemetry(force, tick) {
  if (!telemetryLayers.some((key) => flags[key])) return null;
  if (force || layerCache?.level !== level || tick - layerCache.tick >= 10)
    layerCache = { level, tick, data: unwrap(engine.layers(level)) };
  return layerCache.data;
}

function redrawLayers(force = false) {
  const snapshot = latest;
  const telemetry = readTelemetry(force, snapshot.tick);
  scene.overlay(detail, flags, snapshot, telemetry);
  if ($('stats').open) drawFloorMap(snapshot);
  const legend = $('layerLegend');
  legend.hidden = !telemetry && !flags.density && !flags.search;
  const entries = [];
  if (flags.density) entries.push('Синий · плотность людей');
  if (flags.heat) entries.push('Янтарный · конфликты');
  if (flags.visits) entries.push('Бирюзовый · посещения');
  if (flags.search) entries.push('Сиреневый · узлы поиска');
  if (telemetry) entries.push('Сбор с такта ' + telemetry.since);
  legend.textContent = entries.join('  /  ');
  const exits = $('exitReport');
  exits.hidden = !flags.exitFlow;
  if (flags.exitFlow && telemetry) {
    const groups = telemetry.exits;
    const total = groups.reduce((sum, row) => sum + row[4], 0);
    const open = groups.filter((row) => !row[5]).length;
    exits.textContent = groups.length
      ? `Этаж · выходы ${open}/${groups.length} доступны, ушли ${total}
` +
        groups.filter((row) => row[4] || row[5]).map(([x, y, , waits, released, closed]) =>
          `(${x}, ${y}) · ${closed ? 'закрыт' : 'открыт'} · ушли ${released} · конфликты ${waits}`).join('\n')
      : 'На этом этаже нет выходов';
  }
}

function refreshView(teleport = false) {
  const snapshot = readSnapshot();
  snapshotSpan = teleport ? 1 : Math.max(1, snapshot.tick - latest.tick);
  latest = snapshot;
  scene.updateActors(snapshot, teleport, rate === 4);
  if (selected !== null && (teleport || !playing || snapshot.tick % 3 < snapshotSpan)) inspectAgent(selected, false);
  updateRunStatistics(snapshot);
  if ($('stats').open) drawEvacuationChart();
  redrawLayers(teleport);
  if (playing && snapshot.complete) setPlaying(false);
}
function renderFrame(now) {
  const dt = last ? Math.min((now - last) / 1000, 0.4) : 0;
  last = now;
  try {
    if (playing) {
      acc += dt * rate * 10;
      const budget = Math.min(4, Math.floor(acc));
      if (budget) {
        unwrap(engine.step(budget));
        acc = Math.min(1, acc - budget);
        refreshView();
      }
    }
    // Показываем положение на один такт позади последнего снимка, даже если пришла пачка тактов.
    scene.draw(playing ? 1 - (1 - acc) / snapshotSpan : 1, playing ? dt * rate : 0);
  } catch (err) {
    setPlaying(false);
    showError(err);
  }
  requestAnimationFrame(renderFrame);
}
function bindViewControls() {
  $('stairs').onclick = () => {
    scene.focusStair();
    $('research').open = false;
  };
  $('fit').onclick = () => {
    scene.frameBuilding();
    $('research').open = false;
  };
  $('research').ontoggle = () => {
    if ($('research').open && window.innerWidth <= 1050) $('stats').open = false;
  };
  $('stats').ontoggle = () => {
    if ($('stats').open && window.innerWidth <= 1050) $('research').open = false;
    if ($('stats').open) {
      drawEvacuationChart();
      drawFloorMap(latest);
    }
  };
}

function bindEventDialog() {
  let targets = [];
  function drawEventMap() {
    const canvas = $('eventMap');
    canvas.width = b.width * 4;
    canvas.height = b.height * 4;
    const context = canvas.getContext('2d');
    context.fillStyle = '#141a21';
    context.fillRect(0, 0, canvas.width, canvas.height);
    const start = level * b.width * b.height;
    for (let i = 0; i < b.width * b.height; i++) {
      const tile = b.tiles[start + i];
      if (tile === 17) continue;
      context.fillStyle = tile === 1 || tile === 2 || tile === 15 || tile === 18 ? '#202731' : '#354252';
      context.fillRect((i % b.width) * 4, Math.floor(i / b.width) * 4, 4, 4);
    }
    context.fillStyle = '#68a6a8';
    for (const [, x, y] of targets) context.fillRect(x * 4, y * 4, 4, 4);
    const selected = targets.find(([id]) => id === read('target'));
    if (selected) {
      context.fillStyle = '#c9ff80';
      context.fillRect(selected[1] * 4 - 2, selected[2] * 4 - 2, 8, 8);
    }
  }

  function fillEventTargets() {
    const type = read('eventType'), select = $('target');
    targets = unwrap(engine.eventTargets(type, level));
    select.replaceChildren(...targets.map(([id, x, y]) => new Option(`(${x}, ${y}) · V${id}`, id)));
    const floorWide = type === 10 || type === 11;
    select.disabled = floorWide;
    $('eventMap').hidden = floorWide;
    if (!floorWide && $('eventDialog').open) drawEventMap();
  }

  $('eventMap').onclick = (event) => {
    const rect = event.currentTarget.getBoundingClientRect();
    const x = Math.floor((event.clientX - rect.left) * b.width / rect.width);
    const y = Math.floor((event.clientY - rect.top) * b.height / rect.height);
    const target = targets.find(([, tx, ty]) => tx === x && ty === y);
    if (!target) return;
    $('target').value = target[0];
    drawEventMap();
  };
  $('target').onchange = drawEventMap;
  $('eventButton').onclick = () => {
    fillEventTargets();
    $('eventError').textContent = '';
    $('research').open = false;
    $('eventDialog').showModal();
    if (!$('eventMap').hidden) drawEventMap();
  };
  $('eventType').onchange = fillEventTargets;
  document.querySelector('.close-event').onclick = () => $('eventDialog').close();
  $('eventForm').onsubmit = (e) => {
    e.preventDefault();
    try {
      if (!$('target').value) throw Error('На выбранном этаже нет подходящих клеток.');
      unwrap(engine.incident(read('eventType'), read('target'), read('eventIntensity'), read('eventScale'),
        read('eventDuration') * 10, read('eventDelay') * 10));
      $('eventDialog').close();
    } catch (error) {
      $('eventError').textContent = error.message;
    }
  };
}

function bindIncidentLog() {
  $('eventLog').onclick = () => {
    const rows = unwrap(engine.incidentLog());
    const labels = ['Тревога', 'Закрытие двери', 'Открытие двери', 'Закрытие выхода', 'Открытие выхода',
      'Возгорание', 'Распространение огня', 'Дым', 'Прибытие', 'Отправление', 'Свет выключен',
      'Свет включён', 'Лестница закрыта', 'Лестница открыта', 'Препятствие', 'Препятствие убрано',
      'Зона закрыта', 'Зона открыта', 'Табличка «ВЫХОД» выключена', 'Табличка «ВЫХОД» включена', 'Дым рассеян',
      'Очаг потушен', 'Распространение дыма', 'Ослабление дыма', 'Открытие зоны по таймеру'];
    $('logList').replaceChildren(...rows.map(([tick, type, vertex, applied]) => {
      const row = document.createElement('li');
      row.dataset.pending = String(!applied);
      row.textContent = `${(tick / 10).toFixed(1)} с · ${labels[type] || type}${vertex < 0 ? '' : ' · V' + vertex} · ${applied ? 'применено' : 'ожидает'}`;
      return row;
    }));
    $('logDialog').showModal();
  };
  $('closeLog').onclick = () => $('logDialog').close();
}

function bindPlaybackControls() {
  $('play').onclick = () => setPlaying(!playing);
  $('singleStep').onclick = () => {
    setPlaying(false);
    unwrap(engine.singleStep());
    refreshView(true);
  };
  $('alarm').onclick = () => {
    unwrap(engine.alarm());
    setPlaying(true);
  };
  $('speed').onclick = () => {
    rate = rate === 4 ? 1 : rate * 2;
    $('speed').textContent = '×' + rate;
    scene.setPlaybackResolution(playing && rate === 4);
  };
}

function bindSettings() {
  $('reset').onclick = () => resetSimulation(activeConfig);
  $('strategy').onchange = () => {
    try {
      resetSimulation({ ...activeConfig, strategy: $('strategy').value });
    } catch (error) {
      $('strategy').value = activeConfig.strategy;
      showError(error);
    }
  };
  $('regenerate').onclick = () => {
    const seed = (activeConfig.seed + 1) % 2147483648;
    try {
      resetSimulation({ ...activeConfig, seed });
      $('seed').value = seed;
    } catch (error) {
      showError(error);
    }
  };
  $('map').onchange = () => {
    const map = read('map'),
      cfg = { ...activeConfig, people: [100, 60, 200][map] };
    $('people').value = cfg.people;
    resetSimulation(cfg);
  };
  $('options').onclick = () => {
    $('settings').showModal();
  };
  document.querySelector('.close').onclick = () => $('settings').close();
  $('form').onsubmit = (e) => {
    e.preventDefault();
    try {
      resetSimulation(readSettings());
      $('settings').close();
      document.querySelector('.formerror').textContent = '';
    } catch (err) {
      document.querySelector('.formerror').textContent = err.message;
    }
  };
}

function bindInspector() {
  for (const key of Object.keys(flags))
    $(key).onclick = () => {
      flags[key] = !flags[key];
      $(key).setAttribute('aria-pressed', String(flags[key]));
      if (agentLayers.includes(key) && flags[key] && selected === null) {
        const first = latest.people.find((p) => p[9] === level || p[10] === level);
        if (first) return inspectAgent(first[0]);
      }
      if (key === 'history' && selected !== null) return inspectAgent(selected);
      redrawLayers(true);
    };
  $('dismiss').onclick = () => {
    clearSelection();
    redrawLayers();
  };
}

function bindCsvExport() {
  $('csv').onclick = () => {
    try {
      const url = URL.createObjectURL(new Blob([unwrap(engine.csv())], { type: 'text/csv;charset=utf-8' }));
      const a = document.createElement('a');
      a.href = url;
      a.download = 'evac-' + activeConfig.seed + '.csv';
      a.click();
      setTimeout(() => URL.revokeObjectURL(url), 2000);
    } catch (error) {
      showError(error);
    }
  };
}
async function boot() {
  const url = new URL('./wasm/engine.mjs', document.baseURI).href;
  const { default: init } = await import(/* @vite-ignore */ url);
  const module = await init();
  engine = new module.Session();
  createFields(engine.viewSettings());
  scene = new Scenery(inspectAgent);
  await scene.load();
  resetSimulation(readSettings());
  bindViewControls();
  bindEventDialog();
  bindIncidentLog();
  bindPlaybackControls();
  bindSettings();
  bindInspector();
  bindCsvExport();
  requestAnimationFrame(renderFrame);
  window.addEventListener(
    'pagehide',
    (e) => {
      if (!e.persisted) engine.delete();
    },
    { once: true },
  );
}
boot().catch((err) => {
  showError(err);
  $('status').textContent = 'Ошибка загрузки';
});
