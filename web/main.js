import './style.css';
import { Scenery } from './scenery.js';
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
];
const flags = { graph: false, sight: false, path: false, heat: false };
const fields = [
  ['seed', 'Seed', 42, 0, 2147483647],
  ['people', 'Люди', 200, 1, 1000],
  ['employees', 'Сотрудники, %', 35, 0, 100],
  ['visitors', 'Посетители, %', 35, 0, 100],
  ['selfish', 'Доля эгоистов, %', 30, 0, 100],
  ['vision', 'Радиус обзора, м', 6, 1, 12],
  ['fov', 'Поле зрения, °', 120, 45, 360],
  ['limit', 'Лимит, такты по 0,1 с', 6000, 1, 36000],
  ['capacity', 'Мест в вертолёте', 8, 1, 1000],
  ['speedPercent', 'Темп ходьбы, %', 100, 50, 150],
];
for (const [id, title, value, min, max] of fields) {
  const label = document.createElement('label'),
    input = document.createElement('input');
  label.textContent = title;
  Object.assign(input, { id, type: 'number', min, max, value, required: true });
  label.append(input);
  document.querySelector('.fields').append(label);
}
const read = (id) => Number($(id).value);
let engine,
  scene,
  b,
  level = 4,
  current = 1,
  mode = 1,
  playing = false,
  rate = 1,
  selected = null,
  detail = null,
  activeConfig;
let snapshots = [],
  series = [[], []],
  acc = 0,
  last = 0;
function unwrap(result) {
  if (!result.ok) throw Error(result.message);
  return result.value;
}
function message(err) {
  $('error').hidden = false;
  $('error').textContent = err.message;
  console.error(err);
}
function pause(active) {
  unwrap(engine.play(active));
  playing = active;
  scene.redraw = true;
  $('play').textContent = active ? 'Ⅱ' : '▶';
}
function switchFloor(f) {
  level = f;
  selected = null;
  $('inspector').hidden = true;
  detail = null;
  scene.selectFloor(level);
  for (const btn of $('floors').children) btn.classList.toggle('selected', +btn.value === level);
  $('roomTitle').textContent = b.map === 2 && f === b.floors - 1 ? 'Вертолётная площадка' : room[b.map];
  refresh(true);
}
function settings() {
  return Object.fromEntries([...fields.map(([id]) => [id, read(id)]), ['hazards', $('hazards').checked]]);
}
function reset(cfg, selectedMap = read('map'), selectedMode = read('mode')) {
  unwrap(
    engine.reset(
      selectedMap,
      selectedMode,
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
    ),
  );
  activeConfig = { ...cfg };
  mode = selectedMode;
  current = mode === 2 ? 0 : mode;
  if (!b || b.map !== selectedMap || b.seed !== cfg.seed) {
    b = unwrap(engine.geometry());
    b.seed = cfg.seed;
    scene.reset(b);
  }
  scene.clearActors();
  pause(false);
  $('error').hidden = true;
  acc = 0;
  series = [[], []];
  snapshots = [];
  $('floors').replaceChildren();
  for (let f = b.floors - 1; f >= 0; --f) {
    const button = document.createElement('button');
    const label = b.map === 1 ? '−' + (b.floors - f) : f + 1;
    button.textContent = label;
    button.value = f;
    button.setAttribute('aria-label', 'Этаж ' + label);
    button.onclick = () => switchFloor(f);
    $('floors').append(button);
  }
  $('mapSize').textContent = b.width + ' × ' + b.height;
  switchFloor(b.map === 2 ? 4 : 0);
  if (mode === 2) $('stats').open = true;
}
function canvas2d(el) {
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
function mini(s) {
  const [ctx, w, h] = canvas2d($('mini')),
    scale = Math.min((w - 8) / b.width, (h - 5) / b.height);
  ctx.save();
  ctx.translate((w - scale * b.width) / 2, (h - scale * b.height) / 2);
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
  ];
  for (let i = 0; i < b.width * b.height; i++) {
    ctx.fillStyle = colors[b.tiles[level * b.width * b.height + i]];
    ctx.fillRect(i % b.width, (i / b.width) | 0, 1, 1);
  }
  for (const [id, x, y, , , , , , , owner] of s.people)
    if (owner === level) {
      ctx.fillStyle = id === selected ? '#fff' : '#c3ef95';
      ctx.fillRect(x + 0.1, y + 0.1, 0.82, 0.82);
    }
  for (const [x, y, f, t] of s.hazards)
    if (f === level) {
      ctx.fillStyle = t === 2 ? '#f69260' : '#ba8274';
      ctx.fillRect(x, y, 1, 1);
    }
  if (detail && flags.sight) {
    const known = new Set(detail.known);
    ctx.fillStyle = 'rgba(12,16,24,.75)';
    for (let i = 0; i < b.width * b.height; i++)
      if (!known.has(level * b.width * b.height + i)) ctx.fillRect(i % b.width, (i / b.width) | 0, 1, 1);
  }
  ctx.restore();
}
function chart() {
  const [ctx, w, h] = canvas2d($('chart'));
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
function inspect(id) {
  selected = id;
  detail = unwrap(engine.inspect(current, id));
  $('inspector').hidden = false;
  const k = detail;
  const role = ['Сотрудник', 'Посетитель', 'Незнакомец'][k.role];
  $('agentInfo').innerHTML = [
    `<strong>Агент ${id + 1}</strong>`,
    `${role} · ${(k.speed / 100).toFixed(2)} м/с`,
    `Эгоизм ${k.selfish}% · ${states[k.state]}`,
    `Обзор ${k.radius} м · ${k.angle}°`,
    reasons[k.reason],
    `Видит клеток: ${k.visible.length} · знает: ${k.known.length}`,
    `Известные клетки выхода: ${k.exits}`,
    `Осталось шагов: ${Math.max(0, k.route.length - 1)}`,
  ].join('<br>');
  scene.overlay(detail, flags, snapshots[current]);
}
function refresh(jump = false) {
  for (let p = 0; p < 2; p++)
    if (mode === 2 || mode === p) {
      const snap = unwrap(engine.snapshot(p));
      snapshots[p] = snap;
      if (!series[p].length || series[p].at(-1)[0] !== snap.tick) series[p].push([snap.tick, snap.evacuated]);
    }
  const s = snapshots[current];
  scene.snapshot(s, jump);
  if (selected !== null) inspect(selected);
  else scene.overlay(null, flags, s);
  if (b.map === 2 && level === b.floors - 1)
    $('roomTitle').textContent = s.helicopter
      ? `Вертолёт на площадке · ${s.capacity} мест`
      : `Вертолётная площадка · увезено последним рейсом: ${s.passengers}`;
  const seconds = Math.floor(s.timeline / 10);
  $('time').textContent =
    String(Math.floor(seconds / 60)).padStart(2, '0') + ':' + String(seconds % 60).padStart(2, '0');
  $('status').textContent = s.complete ? 'Прогон завершён' : s.alarm ? 'Эвакуация' : 'Обычная жизнь';
  $('status').classList.toggle('alarm', s.alarm);
  $('rescued').textContent = s.evacuated;
  $('of').textContent = 'из ' + s.total;
  const percent = Math.round(s.fraction * 100) + '%';
  $('percent').textContent = percent;
  $('progress').style.width = percent;
  $('moving').textContent = s.moving;
  $('stranded').textContent = s.stranded;
  $('onFloor').textContent = s.floors[level];
  $('waiting').textContent = s.waiting;
  $('conflicts').textContent = s.conflicts;
  $('pushes').textContent = s.pushes;
  $('chartUnit').textContent = 'чел. · 0–' + Math.max(10, s.timeline / 10).toFixed(0) + ' с';
  $('comparison').replaceChildren();
  if (mode === 2)
    for (let p = 0; p < 2; p++) {
      const btn = document.createElement('button');
      btn.textContent = (p ? 'B · Frontier ' : 'A · Reactive ') + snapshots[p].evacuated + '/' + s.total;
      btn.setAttribute('aria-pressed', String(current === p));
      btn.onclick = () => {
        current = p;
        selected = detail = null;
        $('inspector').hidden = true;
        scene.clearActors();
        refresh(true);
      };
      $('comparison').append(btn);
    }
  else $('comparison').textContent = current ? 'B · Frontier' : 'A · Reactive';
  if ($('stats').open) {
    chart();
    mini(s);
  }
  if (playing && snapshots.filter(Boolean).every((s) => s.complete)) pause(false);
}
function frame(now) {
  const dt = last ? Math.min((now - last) / 1000, 0.4) : 0;
  last = now;
  try {
    if (playing) {
      acc += dt * rate * 10;
      let budget = Math.min(4, Math.floor(acc));
      if (budget) {
        unwrap(engine.step(budget));
        acc -= budget;
        refresh();
      }
    }
    scene.draw(playing ? Math.min(1, acc) : 1, playing ? dt * rate : 0);
  } catch (err) {
    pause(false);
    message(err);
  }
  requestAnimationFrame(frame);
}
function wire() {
  $('stairs').onclick = () => {
    scene.focusStair();
    $('research').open = false;
  };
  $('fit').onclick = () => {
    scene.frameBuilding();
    $('research').open = false;
  };
  $('research').ontoggle = () => {
    if ($('research').open && window.innerWidth < 760) $('stats').open = false;
  };
  $('stats').ontoggle = () => {
    if ($('stats').open && window.innerWidth < 760) $('research').open = false;
    if ($('stats').open) {
      chart();
      mini(snapshots[current]);
    }
  };
  function targets() {
    const type = read('eventType'),
      select = $('target');
    select.replaceChildren();
    const area = b.width * b.height;
    for (let i = level * area; i < (level + 1) * area; i++) {
      const t = b.tiles[i],
        id = b.ids[i];
      if (
        id < 0 ||
        ((type === 1 || type === 2) && t !== 7) ||
        ((type === 3 || type === 4) && t !== 9 && t !== 10)
      )
        continue;
      select.add(
        new Option('(' + (i % b.width) + ', ' + (Math.floor(i / b.width) % b.height) + ') · V' + id, id),
      );
    }
  }
  $('eventButton').onclick = () => {
    targets();
    $('eventError').textContent = '';
    $('research').open = false;
    $('eventDialog').showModal();
  };
  $('eventType').onchange = targets;
  document.querySelector('.close-event').onclick = () => $('eventDialog').close();
  $('eventForm').onsubmit = (e) => {
    e.preventDefault();
    try {
      if (!$('target').value) throw Error('На выбранном этаже нет подходящих клеток.');
      unwrap(engine.event(read('eventType'), read('target')));
      $('eventDialog').close();
    } catch (error) {
      $('eventError').textContent = error.message;
    }
  };
  $('play').onclick = () => pause(!playing);
  $('alarm').onclick = () => {
    unwrap(engine.event(0, 0));
    pause(true);
  };
  $('speed').onclick = () => {
    rate = rate === 4 ? 1 : rate * 2;
    $('speed').textContent = '×' + rate;
  };
  $('reset').onclick = () => reset(activeConfig);
  $('map').onchange = () => {
    const map = read('map'),
      cfg = { ...activeConfig, people: [100, 60, 200][map] };
    $('people').value = cfg.people;
    reset(cfg);
  };
  $('mode').onchange = () => reset(activeConfig);
  $('options').onclick = () => {
    $('settings').showModal();
  };
  document.querySelector('.close').onclick = () => $('settings').close();
  $('form').onsubmit = (e) => {
    e.preventDefault();
    try {
      reset(settings());
      $('settings').close();
      document.querySelector('.formerror').textContent = '';
    } catch (err) {
      document.querySelector('.formerror').textContent = err.message;
    }
  };
  for (const key of Object.keys(flags))
    $(key).onclick = () => {
      flags[key] = !flags[key];
      $(key).setAttribute('aria-pressed', String(flags[key]));
      if ((key === 'sight' || key === 'path') && flags[key] && selected === null) {
        const first = snapshots[current].people.find((p) => p[9] === level || p[10] === level);
        if (first) inspect(first[0]);
      }
      scene.overlay(detail, flags, snapshots[current]);
    };
  $('dismiss').onclick = () => {
    selected = null;
    detail = null;
    $('inspector').hidden = true;
    scene.overlay(null, flags, snapshots[current]);
  };
  $('csv').onclick = () => {
    const url = URL.createObjectURL(new Blob([engine.csv()], { type: 'text/csv;charset=utf-8' }));
    const a = document.createElement('a');
    a.href = url;
    a.download = 'evac-' + activeConfig.seed + '.csv';
    a.click();
    setTimeout(() => URL.revokeObjectURL(url), 2000);
  };
}
async function boot() {
  const url = new URL('./wasm/engine.mjs', document.baseURI).href;
  const { default: init } = await import(/* @vite-ignore */ url);
  const module = await init();
  engine = new module.Session();
  scene = new Scenery(inspect);
  await scene.load();
  reset(settings());
  wire();
  requestAnimationFrame(frame);
  window.addEventListener(
    'pagehide',
    (e) => {
      if (!e.persisted) engine.delete();
    },
    { once: true },
  );
}
boot().catch((err) => {
  message(err);
  $('status').textContent = 'Ошибка загрузки';
});
