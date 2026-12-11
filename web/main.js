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
  'Нет достижимой границы исследования',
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
  ['incidentProbability', 'Вероятность за интервал, %', 65, 0, 100],
  ['incidentInterval', 'Интервал, такты', 240, 40, 36000],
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
function createFields({ vision, fov, maximumVision }) {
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
  current = 1,
  soloStrategy = read('mode'),
  comparisonEnabled = false,
  playing = false,
  rate = 1,
  selected = null,
  detail = null,
  activeConfig;
let snapshots = [],
  series = [[], []],
  acc = 0,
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
  playing = active;
  scene.redraw = true;
  $('play').textContent = active ? 'Ⅱ' : '▶';
}
function clearSelection() {
  if (selected !== null) unwrap(engine.watch(current, -1));
  selected = detail = null;
  $('inspector').hidden = true;
}

function switchFloor(f) {
  level = f;
  clearSelection();
  scene.selectFloor(level);
  for (const btn of $('floors').children) {
    const active = +btn.value === level;
    btn.classList.toggle('selected', active);
    btn.setAttribute('aria-pressed', String(active));
  }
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
    simulationMode: read('simulationMode'),
  };
}
function resetSimulation(cfg, selectedMap = read('map'), strategy = soloStrategy, compare = comparisonEnabled) {
  const changeMap = !b || b.map !== selectedMap;
  const changeGeometry = changeMap || b.seed !== cfg.seed;
  unwrap(
    engine.reset(
      selectedMap,
      compare ? 2 : strategy,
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
      cfg.simulationMode,
      cfg.incidentProbability,
      cfg.incidentInterval,
      cfg.incidentIntensity,
      cfg.incidentScale,
    ),
  );
  selected = detail = null;
  layerCache = null;
  activeConfig = { ...cfg };
  soloStrategy = strategy;
  comparisonEnabled = compare;
  $('mode').disabled = comparisonEnabled;
  $('compareToggle').setAttribute('aria-pressed', String(comparisonEnabled));
  current = comparisonEnabled ? 0 : soloStrategy;
  if (changeGeometry) {
    b = unwrap(engine.geometry());
    b.seed = cfg.seed;
    scene.reset(b);
  } else scene.clearActors();
  setPlaying(false);
  $('error').hidden = true;
  acc = 0;
  series = [[], []];
  snapshots = [];
  $('floors').replaceChildren();
  for (let f = b.floors - 1; f >= 0; --f) {
    const button = document.createElement('button');
    const label = floorLabel(b.levels[f]);
    button.textContent = label;
    button.value = f;
    button.setAttribute('aria-label', 'Этаж ' + label);
    button.onclick = () => switchFloor(f);
    $('floors').append(button);
  }
  $('mapSize').textContent = b.width + ' × ' + b.height;
  $('layoutInfo').textContent = `Seed ${b.seed} · помещений ${b.rooms.length} · лестниц ${b.wells.length} · предметов ${b.fixtures.length}`;
  if (changeMap) {
    const entrance = b.levels.findIndex(({ role }) => role === FloorRole.Entrance);
    level = entrance >= 0 ? entrance : b.map === 2 ? 4 : 0;
  }
  switchFloor(level);
  if (comparisonEnabled) $('stats').open = true;
}
function clearCanvas(el) {
  const w = Math.max(1, Math.round(el.clientWidth * 2)),
    h = Math.max(1, Math.round(el.clientHeight * 2));
  if (el.width !== w || el.height !== h) {
    el.width = w;
    el.height = h;
  }
  const ctx = el.getContext('2d');
  ctx.clearRect(0, 0, w, h);
  return [ctx, w, h];
}
function drawFloorMap(s) {
  const [ctx, w, h] = clearCanvas($('mini')),
    { left, top, right, bottom } = b.levels[level],
    scale = Math.min((w - 8) / (right - left), (h - 5) / (bottom - top));
  ctx.save();
  ctx.translate((w - scale * (left + right)) / 2, (h - scale * (top + bottom)) / 2);
  ctx.scale(scale, scale);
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
  if (detail && (flags.memory || flags.sight)) {
    const known = new Set(detail.known);
    ctx.fillStyle = 'rgba(12,16,24,.75)';
    for (let i = 0; i < b.width * b.height; i++)
      if (!known.has(level * b.width * b.height + i)) ctx.fillRect(i % b.width, (i / b.width) | 0, 1, 1);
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
  const end = Math.max(100, ...series.map((rows) => rows.at(-1)?.[0] ?? 0));
  for (let p = 0; p < 2; p++)
    if (series[p].length) {
      ctx.beginPath();
      ctx.strokeStyle = p ? '#ab97f1' : '#c9ef9a';
      ctx.lineWidth = 3;
      const total = activeConfig.people;
      series[p].forEach(([t, v], i) => {
        const x = (t / end) * w,
          y = h - 3 - (v / total) * (h - 6);
        if (i) ctx.lineTo(x, y);
        else ctx.moveTo(x, y);
      });
      ctx.stroke();
    }
}
function inspectAgent(id, redraw = true) {
  if (selected !== id) unwrap(engine.watch(current, id));
  selected = id;
  detail = unwrap(engine.inspect(current, id, level));
  $('inspector').hidden = false;
  const k = detail;
  const goal = k.route.length > 1 ? k.route.at(-1) : null;
  const algorithm = ['', 'Поиск в ширину', 'Дейкстра'][k.searchKind];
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
    k.firstStair >= 0 ? `Замечена лестница · ${(k.firstStair / 10).toFixed(1)} с` : '',
    k.firstExit >= 0 ? `Замечен выход · ${(k.firstExit / 10).toFixed(1)} с` : '',
    k.goalReached >= 0 ? `Первая цель достигнута за ${(k.goalReached / 10).toFixed(1)} с от старта` : '',
    k.failedSearches ? `Поиск без пути к выходу · ${k.failedSearches}` : '',
    k.conflicts || k.cycles ? `Конфликты · ${k.conflicts} · циклы · ${k.cycles}` : '',
    `Видит: ${k.visible.length} · помнит на этаже: ${k.known.length}`,
    k.levelBelief === undefined ? 'Предполагаемый этаж неизвестен'
      : `Предполагаемый этаж ${floorLabel({ number: k.levelBelief })} · ${source}, уверенность ${k.levelConfidence}%`,
    k.streetBelief === undefined ? '' : `Уровень улицы по памяти · ${k.streetBelief}`,
    signs.length ? `Прочитал: ${signs.join(', ')}` : '',
    `Последнее новое наблюдение · такт ${k.lastProgress}`,
    `Известные клетки выхода: ${k.exits} · повторных посещений: ${k.revisits}`,
    goal ? `Цель на плане · (${goal[0]}, ${goal[1]}), этаж ${floorLabel(b.levels[goal[2]])}` : 'Маршрут пока не выбран',
    k.replannedAt >= 0 ? `Перепланирование на такте ${k.replannedAt}` : '',
    `Шагов: ${Math.max(0, k.route.length - 1)} · в заторе: ${k.blockedTicks} такт.`,
    algorithm ? `${algorithm} · ${k.searchCount} вершин, такт ${k.searchTick}` : 'Поиск ещё не записан',
  ].filter(Boolean).join('<br>');
  if (redraw) redrawLayers(true);
}
function readRunSnapshots() {
  for (let run = 0; run < 2; run++) {
    if (!comparisonEnabled && soloStrategy !== run) continue;
    const snapshot = unwrap(run === current ? engine.snapshot(run) : engine.summary(run));
    if (run === current) {
      const { people, peopleStride } = snapshot;
      snapshot.people = Array.from({ length: people.length / peopleStride }, (_, i) =>
        people.subarray(i * peopleStride, (i + 1) * peopleStride),
      );
    }
    snapshots[run] = snapshot;
    const history = series[run];
    if (history.at(-1)?.[0] !== snapshot.tick) history.push([snapshot.tick, snapshot.evacuated]);
  }
}

function updateRunStatistics(snapshot) {
  if (b.levels[level].role === FloorRole.Roof)
    $('roomTitle').textContent = snapshot.helicopter
      ? `Вертолёт на площадке · ${snapshot.capacity} мест`
      : `Вертолётная площадка · увезено последним рейсом: ${snapshot.passengers}`;
  const seconds = Math.floor(snapshot.timeline / 10);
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
  $('chartUnit').textContent = 'чел. · 0–' + Math.max(10, snapshot.timeline / 10).toFixed(0) + ' с';
}

function selectComparedRun(run) {
  clearSelection();
  current = run;
  scene.clearActors();
  refreshView(true);
}

function updateComparison(total) {
  const panel = $('comparison');
  if (!comparisonEnabled) {
    panel.textContent = current ? 'Frontier' : 'Reactive Greedy';
    return;
  }
  if (panel.children.length !== 2) {
    panel.replaceChildren(...[0, 1].map((run) => {
      const button = document.createElement('button');
      button.onclick = () => selectComparedRun(run);
      return button;
    }));
  }
  for (let run = 0; run < 2; run++) {
    const button = panel.children[run];
    const label = run ? 'B · Frontier' : 'A · Reactive Greedy';
    button.textContent = label + ' ' + snapshots[run].evacuated + '/' + total;
    button.setAttribute('aria-pressed', String(current === run));
  }
}

function readTelemetry(force, tick) {
  if (!telemetryLayers.some((key) => flags[key])) return null;
  const key = current + '/' + level;
  if (force || layerCache?.key !== key || tick - layerCache.tick >= 10)
    layerCache = { key, tick, data: unwrap(engine.layers(current, level)) };
  return layerCache.data;
}

function redrawLayers(force = false) {
  const snapshot = snapshots[current];
  const telemetry = readTelemetry(force, snapshot.tick);
  scene.overlay(detail, flags, snapshot, telemetry);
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
  readRunSnapshots();
  const snapshot = snapshots[current];
  scene.updateActors(snapshot, teleport);
  if (selected !== null && (teleport || snapshot.tick % 3 === 0 || !playing)) inspectAgent(selected, false);
  redrawLayers(teleport);
  updateRunStatistics(snapshot);
  updateComparison(snapshot.total);
  if ($('stats').open) {
    drawEvacuationChart();
    drawFloorMap(snapshot);
  }
  if (playing && snapshots.filter(Boolean).every((run) => run.complete)) setPlaying(false);
}
function renderFrame(now) {
  const dt = last ? Math.min((now - last) / 1000, 0.4) : 0;
  last = now;
  try {
    if (playing) {
      acc += dt * rate * 10;
      let budget = Math.min(4, Math.floor(acc));
      if (budget) {
        unwrap(engine.step(budget));
        acc -= budget;
        refreshView();
      }
    }
    scene.draw(playing ? Math.min(1, acc) : 1, playing ? dt * rate : 0);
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
      drawFloorMap(snapshots[current]);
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
    const rows = unwrap(engine.incidentLog(current));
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
  };
}

function bindSettings() {
  $('reset').onclick = () => resetSimulation(activeConfig);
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
  $('mode').onchange = () => resetSimulation(activeConfig, read('map'), read('mode'));
  $('compareToggle').onclick = () => resetSimulation(activeConfig, read('map'), soloStrategy, !comparisonEnabled);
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
        const first = snapshots[current].people.find((p) => p[9] === level || p[10] === level);
        if (first) return inspectAgent(first[0]);
      }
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
