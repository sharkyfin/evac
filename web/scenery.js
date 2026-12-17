import * as T from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';
import { mergeGeometries } from 'three/addons/utils/BufferGeometryUtils.js';
import { clone } from 'three/addons/utils/SkeletonUtils.js';
import { FloorRole, floorLabel } from './levels.js';

const cube = new T.BoxGeometry(),
  ball = new T.IcosahedronGeometry(1, 0);
const tube = new T.CylinderGeometry(1, 0.8, 1, 10);
const animationTime = { value: 0 };
const fireTick = { value: 0 };
const flameMaterial = new T.MeshBasicMaterial({ vertexColors: true, toneMapped: false });
flameMaterial.onBeforeCompile = (shader) => {
  shader.uniforms.fireTime = animationTime;
  shader.uniforms.fireTick = fireTick;
  shader.vertexShader = 'uniform float fireTime, fireTick;\nattribute float ignitionTick;\n' + shader.vertexShader.replace('#include <begin_vertex>', `
    #include <begin_vertex>
    float phase = fireTime * 10.0 + dot(instanceMatrix[3].xz, vec2(0.9, 1.3));
    float growth = smoothstep(0.0, 30.0, fireTick - ignitionTick);
    transformed.xz += position.y * 0.10 * vec2(sin(phase + position.x * 6.0), cos(phase));
    transformed.y *= 1.0 + 0.19 * sin(phase + position.z * 7.0);
    transformed *= mix(vec3(0.42, 0.24, 0.42), vec3(1.0), growth);
  `);
};
const flame = mergeGeometries([[0, 0, 0.51, 3.05], [-0.29, -0.13, 0.33, 1.65], [0.25, 0.21, 0.36, 2.05]]
  .map(([x, z, radius, height]) => {
    const geometry = new T.ConeGeometry(radius, height, 6, 3).toNonIndexed();
    const p = geometry.attributes.position, colors = [];
    const ember = new T.Color('#d94817'), yellow = new T.Color('#fff378'), orange = new T.Color('#ff701b');
    for (let i = 0; i < p.count; i++) {
      const t = p.getY(i) / height + 0.5;
      p.setXYZ(i, p.getX(i) + x + t * x * 0.55, t * height, p.getZ(i) + z);
      const color = t < 0.33 ? ember.clone().lerp(yellow, t / 0.33) : yellow.clone().lerp(orange, (t - 0.33) / 0.67);
      colors.push(color.r, color.g, color.b);
    }
    geometry.setAttribute('color', new T.Float32BufferAttribute(colors, 3));
    return geometry;
  }));
const palette = new Map();
function material(color, alpha = 1) {
  const key = color + ':' + alpha;
  if (!palette.has(key))
    palette.set(
      key,
      new T.MeshStandardMaterial({
        color,
        roughness: 0.7,
        metalness: 0.15,
        flatShading: true,
        transparent: alpha < 1,
        opacity: alpha,
        depthWrite: alpha === 1,
      }),
    );
  return palette.get(key);
}
// Собираем повторяющиеся предметы одного материала в один вызов отрисовки.
class Parts {
  items = new Map();
  part(x, y, z, w, h, d, color, shape = cube, alpha = 1, angle = 0, pitch = 0) {
    const mat = color.isMaterial ? color : material(color, alpha),
      key = shape.uuid + mat.uuid;
    if (!this.items.has(key)) this.items.set(key, { shape, mat, matrices: [] });
    const o = new T.Object3D();
    o.position.set(x, y, z);
    o.scale.set(w, h, d);
    o.rotation.set(pitch, angle, 0, 'YXZ');
    o.updateMatrix();
    this.items.get(key).matrices.push(o.matrix);
  }
  finish(shadows = true) {
    const group = new T.Group();
    for (const { shape, mat, matrices } of this.items.values()) {
      const mesh = new T.InstancedMesh(shape, mat, matrices.length);
      matrices.forEach((v, i) => mesh.setMatrixAt(i, v));
      mesh.castShadow = shadows;
      mesh.receiveShadow = true;
      group.add(mesh);
    }
    return group;
  }
}
function disposeGroup(group) {
  group.traverse((o) => {
    if (o.isInstancedMesh) o.dispose();
    if (o.userData.ownGeometry) o.geometry.dispose();
    if (o.userData.ownMaterial) o.material.dispose();
  });
  group.removeFromParent();
}
const maxPixelRatio = 1.7;
function canvasView(host, shadows) {
  const canvas = document.createElement('canvas');
  const renderer = new T.WebGLRenderer({ canvas, alpha: true, antialias: true, powerPreference: 'high-performance' });
  renderer.setPixelRatio(Math.min(window.devicePixelRatio, maxPixelRatio));
  renderer.shadowMap.enabled = shadows;
  renderer.shadowMap.type = T.PCFSoftShadowMap;
  renderer.toneMapping = T.ACESFilmicToneMapping;
  renderer.toneMappingExposure = 1.16;
  host.append(canvas);
  const scene = new T.Scene();
  scene.add(new T.HemisphereLight(0xffeed9, 0x8394ae, 1.65));
  const sun = new T.DirectionalLight(0xffd4a0, 2.55);
  const center = shadows ? 40 : 0;
  sun.target.position.set(center, 0, center);
  scene.add(sun.target);
  sun.position.set(center - 48, 96, center + 36);
  sun.castShadow = shadows;
  Object.assign(sun.shadow.camera, { left: -73, right: 73, top: 73, bottom: -73, near: 1, far: 230 });
  sun.shadow.mapSize.set(2048, 2048);
  sun.shadow.normalBias = 0.035;
  sun.shadow.bias = -0.0002;
  scene.add(sun);
  const camera = new T.OrthographicCamera(-1, 1, 1, -1, 0.1, 350);
  return { renderer, scene, camera, host };
}
const rendererSize = new T.Vector2();
function fit({ host, camera, renderer }, minWidth, minHeight) {
  const { clientWidth: w, clientHeight: h } = host;
  if (!h || !w) return;
  const aspect = w / h;
  const height = Math.max(minHeight, minWidth / aspect) * 1.13;
  camera.left = (-height * aspect) / 2;
  camera.right = -camera.left;
  camera.top = height / 2;
  camera.bottom = -camera.top;
  camera.updateProjectionMatrix();
  renderer.getSize(rendererSize);
  if (rendererSize.x !== w || rendererSize.y !== h) renderer.setSize(w, h, false);
}
function helicopter() {
  const p = new Parts();
  p.part(0, 0.35, 0, 1.6, 0.68, 0.76, '#e1b14c', ball);
  p.part(0.65, 0.39, 0, 0.7, 0.5, 0.68, '#304d5a', ball);
  p.part(-1, 0.52, 0, 1.25, 0.18, 0.2, '#d7cba8');
  p.part(-1.6, 0.65, 0, 0.18, 0.55, 0.12, '#e6ba58');
  p.part(0, 0.8, 0, 0.12, 0.43, 0.12, '#33414b');
  p.part(0, -0.08, 0.32, 1.5, 0.07, 0.07, '#293943');
  p.part(0, -0.08, -0.32, 1.5, 0.07, 0.07, '#293943');
  const g = p.finish(),
    rotor = new T.Mesh(cube, material('#343f48'));
  rotor.scale.set(3.35, 0.055, 0.15);
  rotor.position.y = 1.02;
  g.add(rotor);
  g.userData.rotor = rotor;
  return g;
}
// Один профиль для миниатюры и большого разреза. Соседние пояса используют
// общее граничное кольцо. Высота и поворот меняются непрерывно между плитами.
const twist = Math.PI / 48;
const overviewTwist = Math.PI / 22;
const overviewHeight = 1.35;

function towerProfile(b, mini) {
  return mini
    ? { bays: 10, halfX: 2.65, halfZ: 1.95, exponent: 5, twist: overviewTwist }
    : { bays: 28, halfX: b.width / 2, halfZ: b.height / 2, exponent: 28, twist };
}

function towerCorner(profile, index, level, height, offset = 0) {
  const { bays, halfX, halfZ, exponent } = profile;
  const side = Math.floor(index / bays) % 4;
  const u = (2 * (index % bays)) / bays - 1;
  const radius = 1 / Math.pow(1 + Math.pow(Math.abs(u), exponent), 1 / exponent);
  const x = [1, -u, -1, u][side] * (halfX + offset) * radius;
  const z = [u, 1, -u, -1][side] * (halfZ + offset) * radius;
  const angle = level * profile.twist;
  return new T.Vector3(x * Math.cos(angle) + z * Math.sin(angle), height, z * Math.cos(angle) - x * Math.sin(angle));
}

function tower(b, floor, mini = false) {
  const vertices = [],
    colors = [];
  const profile = towerProfile(b, mini);
  const { bays } = profile, strips = 4;
  const height = mini ? overviewHeight : b.floorHeight;
  const base = b.levels[floor].height / b.floorHeight * height - (mini ? 0 : 0.41);
  const corner = (index, t, offset = 0) => towerCorner(profile, index, floor + t, base + t * height, offset);
  function quad(a, b, c, d, color) {
    for (const v of [a, b, d, b, c, d]) {
      vertices.push(v.x, v.y, v.z);
      colors.push(color.r, color.g, color.b);
    }
  }
  const steel = new T.Color('#9eb2c4'),
    rib = new T.Color('#e2e4e4');
  for (let i = 0; i < 4 * bays; ++i) {
    const hash = (i * 37 + floor * 53 + i * floor * 11) % 101;
    const lit = hash < 13;
    const glass = new T.Color(lit ? '#eec58b' : ['#36577a', '#436b8e', '#294965', '#375b79'][hash % 4]);
    for (let j = 0; j < strips; ++j) {
      const t = j / strips,
        next = (j + 1) / strips;
      const a = corner(i, t),
        right = corner(i + 1, t),
        high = corner(i + 1, next),
        left = corner(i, next);
      quad(a, right, high, left, j === 0 ? new T.Color('#243e58') : glass);
      const offset = mini ? 0.018 : 0.085;
      const start = corner(i, t, offset),
        end = corner(i, next, offset);
      const major = i % bays === 0 || i % bays === bays / 2;
      const width = major ? 0.39 : 0.047;
      quad(
        start,
        start.clone().lerp(corner(i + 1, t, offset), width),
        end.clone().lerp(corner(i + 1, next, offset), width),
        end,
        major ? rib : steel,
      );
      if (j === 0 || j === strips - 1) {
        const y = j === 0 ? t : next - 0.055;
        const h = j === 0 ? 0.036 : 0.055;
        quad(
          corner(i, y, offset),
          corner(i + 1, y, offset),
          corner(i + 1, y + h, offset),
          corner(i, y + h, offset),
          steel,
        );
      }
    }
  }
  return coloredMesh(vertices, colors);
}
function coloredMesh(vertices, colors) {
  const geo = new T.BufferGeometry();
  geo.setAttribute('position', new T.Float32BufferAttribute(vertices, 3));
  geo.setAttribute('color', new T.Float32BufferAttribute(colors, 3));
  geo.computeVertexNormals();
  const mesh = new T.Mesh(
    geo,
    new T.MeshStandardMaterial({
      vertexColors: true,
      side: T.DoubleSide,
      roughness: 0.36,
      metalness: 0.15,
    }),
  );
  mesh.userData.ownGeometry = mesh.userData.ownMaterial = true;
  return mesh;
}
// Кварталы собираются вокруг участка, зарезервированного под весь поворот
// башни. Положение улиц и застройка не зависят от выбранного этажа.
function surroundings(b) {
  const p = new Parts();
  let state = 314159 + b.map;
  function random() {
    state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
    return state / 4294967296;
  }
  function tree(x, z) {
    const size = 1.4 + random() * 0.95;
    p.part(x, 1.6, z, 0.26, 3.2, 0.26, '#554f4b', tube);
    p.part(x, 3.1, z, size, 1.25 * size, size, random() < 0.5 ? '#35605c' : '#486c5d', ball);
    p.part(x + 0.4, 4.2, z - 0.35, size * 0.75, size * 0.85, size * 0.75, '#59796a', ball);
  }
  function building(x, z, w, d) {
    // Низкие корпуса по ближнему краю оставляют разрез открытым.
    const front = z * 0.92 - x * 0.4 > 0 && Math.abs(x * 0.92 + z * 0.4) < 73;
    const floors = 2 + Math.floor(random() * (front ? 2 : 10));
    const tall = floors > 6,
      height = floors * 4.6;
    const wall = tall ? '#334e69' : random() < 0.5 ? '#737988' : '#827875';
    const rim = tall ? '#738599' : '#a49d97';
    p.part(x, 0.06, z, w + 1.6, 0.12, d + 1.6, '#455365');
    p.part(x, height / 2, z, w, height, d, wall);
    for (const alongX of [true, false])
      for (const sign of [-1, 1]) {
        const length = alongX ? w : d,
          depth = alongX ? d : w;
        const bays = Math.max(3, Math.round(length / 3.6)),
          span = length / bays;
        function panel(u, y, width, h, offset, color) {
          const v = sign * (depth / 2 + offset);
          if (alongX) p.part(x + u, y, z + v, width, h, 0.1, color);
          else p.part(x + v, y, z + u, 0.1, h, width, color);
        }
        for (let f = 0; f < floors; ++f) {
          const y = 2.5 + 4.6 * f;
          panel(0, y, length - 0.7, tall ? 3.9 : 2.7, 0.03, f % 3 === 0 ? '#456580' : '#324b64');
          for (let j = 0; j < bays; ++j) {
            if (random() < 0.19)
              panel(
                (j + 0.5) * span - length / 2,
                y,
                span - 0.64,
                tall ? 3.55 : 2.45,
                0.1,
                random() < 0.5 ? '#efbe82' : '#b69979',
              );
          }
        }
        for (let j = 1; j < bays; ++j)
          panel(j * span - length / 2, height / 2, tall ? 0.18 : 0.65, height, 0.17, tall ? rim : wall);
      }
    // Парапет, лифтовая надстройка и вентиляция на разных отметках кровли.
    p.part(x, height + 0.18, z, w + 0.6, 0.38, d + 0.6, rim);
    p.part(x, height + 0.4, z, w - 0.85, 0.15, d - 0.85, '#576574');
    p.part(x - w * 0.16, height + 1.55, z - d * 0.12, w * 0.42, 2.2, d * 0.38, wall);
    for (let j = 0; j < 2; ++j) {
      p.part(x + w * 0.22, height + 0.95, z + j * 3.2 - 1.6, 3.5, 1.1, 2.7, '#94a0a8');
      p.part(x + w * 0.22, height + 1.55, z + j * 3.2 - 1.6, 0.94, 0.1, 0.94, '#425464', tube);
    }
  }
  // Границы кварталов задают оси улиц. Длинные участки делятся на несколько
  // дворов, короткие занимают отдельные дома с отступами от тротуара.
  const edgeX = b.tower ? 65 : b.width / 2 + 16;
  const edgeZ = b.tower ? 65 : b.height / 2 + 16;
  const xs = [-177, -edgeX - 49, -edgeX, edgeX, edgeX + 45, 177];
  const zs = [-177, -edgeZ - 54, -edgeZ, edgeZ, edgeZ + 51, 177];
  p.part(0, -0.6, 0, 380, 0.7, 380, '#293344');
  for (let i = 1; i < xs.length; ++i)
    for (let j = 1; j < zs.length; ++j) {
      const w = xs[i] - xs[i - 1] - 11,
        d = zs[j] - zs[j - 1] - 11;
      const x = (xs[i] + xs[i - 1]) / 2,
        z = (zs[j] + zs[j - 1]) / 2;
      p.part(x, -0.12, z, w, 0.24, d, '#646f7d');
      if (!x && !z) {
        // Швы мощения проходят по всей площади. Цоколь закрывает её центр.
        for (let u = -w / 2 + 4; u < w / 2; u += 4) p.part(u, 0.009, 0, 0.055, 0.016, d, '#55606b');
        for (let v = -d / 2 + 4; v < d / 2; v += 4) p.part(0, 0.01, v, w, 0.016, 0.055, '#55606b');
        continue;
      }
      const nx = Math.max(1, Math.round(w / 37)),
        nz = Math.max(1, Math.round(d / 37));
      for (let a = 0; a < nx; ++a)
        for (let k = 0; k < nz; ++k) {
          const cx = x - w / 2 + ((a + 0.5) * w) / nx,
            cz = z - d / 2 + ((k + 0.5) * d) / nz;
          if (random() < 0.13) {
            p.part(cx, 0.08, cz, w / nx - 5, 0.16, d / nz - 5, '#3e5b55');
            for (let n = 0; n < 9; ++n)
              tree(cx + (random() - 0.5) * (w / nx - 9), cz + (random() - 0.5) * (d / nz - 9));
          } else {
            building(cx, cz, (w / nx) * (0.54 + random() * 0.24), (d / nz) * (0.56 + random() * 0.21));
          }
        }
    }
  for (const alongX of [true, false]) {
    const edge = alongX ? edgeZ : edgeX,
      half = alongX ? edgeX : edgeZ;
    for (const sign of [-1, 1]) {
      const street = sign * edge;
      function box(u, v, y, w, h, d, color) {
        if (alongX) p.part(u, y, street + v, w, h, d, color);
        else p.part(street + v, y, u, d, h, w, color);
      }
      for (const side of [-1, 1]) {
        box(side * (half / 2 - 2), -sign * 8, 0.13, half - 13, 0.22, 3.1, '#415e56');
        if (b.tower) {
          // Скверы остаются за пределами поворотного цоколя.
          const u = side * 42;
          box(u, -sign * 14, 0.36, 15, 0.68, 4.4, '#a4a299');
          box(u, -sign * 14, 0.76, 14.4, 0.22, 3.8, '#445f50');
          for (let n = -5; n <= 5; n += 2) {
            const x = alongX ? u + n : street - sign * 14,
              z = alongX ? street - sign * 14 : u + n;
            p.part(x, 1.25, z, 1.6, 0.9, 1.4, n % 3 ? '#587552' : '#6e875b', ball);
          }
          box(u, -sign * 17, 0.55, 7.5, 0.9, 1.1, '#977555');
        }
      }
      for (let u = -half + 12; u < half - 10; u += 7.5) {
        if (Math.abs(u) < 5) continue;
        if (alongX) tree(u, street - sign * 8);
        else tree(street - sign * 8, u);
      }
      for (let u = -half + 16; u < half - 10; u += 23) {
        if (Math.abs(u) < 4) continue;
        box(u, -sign * 6, 3.4, 0.18, 6.8, 0.18, '#374657');
        box(u, -sign * 5, 6.8, 0.25, 0.18, 2.1, '#374657');
        box(u, -sign * 4.1, 6.67, 0.52, 0.24, 1.12, '#ffdd99');
      }
      for (let u = -half + 9; u < half - 8; u += 6) box(u, 0, -0.22, 2.9, 0.04, 0.15, '#c5beaa');
      for (const end of [-1, 1])
        for (let n = -3; n <= 3; ++n) box(end * (half - 7.5), n * 1.4, -0.21, 2.5, 0.04, 0.64, '#b5babb');
      for (let u = -half + 16; u < half - 13; u += 15 + random() * 19) {
        const lane = random() < 0.5 ? 2.7 : -2.7;
        const color = ['#a25649', '#bcc6cc', '#54728c', '#c69449', '#455368'][Math.floor(random() * 5)];
        box(u, lane, 0, 6, 0.48, 2.9, '#202834');
        box(u, lane, 0.65, 6.2, 1.05, 2.8, color);
        box(u, lane, 1.46, 3.6, 0.75, 2.5, '#26384b');
        box(u, lane, 1.86, 2.75, 0.14, 2.42, color);
        for (const side of [-1, 1])
          box(u + 3.1 * Math.sign(lane), lane + side * 0.91, 0.61, 0.13, 0.4, 0.55, '#ffdc9d');
      }
    }
  }
  return p.finish();
}
// Соединяем два прямоугольных контура четырьмя плоскостями.
function terrainRing(color) {
  const geometry = new T.BufferGeometry();
  geometry.setAttribute('position', new T.BufferAttribute(new Float32Array(24), 3));
  const indices = [];
  for (let i = 0; i < 4; ++i) {
    const next = (i + 1) % 4;
    indices.push(i, next, i + 4, next, next + 4, i + 4);
  }
  geometry.setIndex(indices);
  const mesh = new T.Mesh(geometry, new T.MeshStandardMaterial({ color, roughness: 1, flatShading: true }));
  mesh.userData.ownGeometry = mesh.userData.ownMaterial = true;
  return mesh;
}

function setTerrainRing(mesh, inner, outer, innerY, outerY) {
  const positions = mesh.geometry.getAttribute('position');
  for (const [offset, [left, top, right, bottom], y] of [[0, inner, innerY], [4, outer, outerY]]) {
    positions.setXYZ(offset, left, y, top);
    positions.setXYZ(offset + 1, right, y, top);
    positions.setXYZ(offset + 2, right, y, bottom);
    positions.setXYZ(offset + 3, left, y, bottom);
  }
  positions.needsUpdate = true;
  mesh.geometry.computeVertexNormals();
  mesh.geometry.computeBoundingSphere();
}

// Угол откоса оставляет выбранный этаж видимым при наклоне камеры до 0,65 рад.
const sectionSlope = 0.8;
function positionBunkerSection(terrain, layout, floor) {
  const { cut, ground, horizon, surfaceHeight } = terrain;
  const { left, top, right, bottom, height, role } = floor;
  const x = layout.width / 2, z = layout.height / 2;
  const spread = (surfaceHeight - height) * sectionSlope;
  const footprint = [left - x, top - z, right - x, bottom - z];
  const opening = [left - x - spread, top - z - spread, right - x + spread, bottom - z + spread];
  setTerrainRing(ground, opening, horizon, surfaceHeight, surfaceHeight);
  cut.visible = role !== FloorRole.Entrance;
  if (cut.visible) setTerrainRing(cut, footprint, opening, height, surfaceHeight);
}

function desert(b) {
  const group = new T.Group(),
    p = new Parts();
  const x = b.width / 2,
    z = b.height / 2,
    entrance = b.levels.find(({ role }) => role === FloorRole.Entrance);
  const maxSpread = (entrance.height - b.levels[0].height) * sectionSlope;
  const w = x + maxSpread,
    d = z + maxSpread;
  // Невысокие дюны, выходы породы и редкая растительность за пределами среза.
  for (let i = 0; i < 420; ++i) {
    const px = 124 * Math.sin(481 * i),
      pz = 116 * Math.cos(i * 139);
    const distance = Math.max(Math.abs(px) - w, Math.abs(pz) - d);
    if (distance < 3 || (Math.abs(pz) < 8 && px < 0) || (Math.abs(px) < 19 && pz < 0)) continue;
    if (i % 4 === 0 && distance > 20) {
      p.part(
        px,
        -0.75,
        pz,
        12 + (i % 11),
        2 + (i % 5),
        7 + (i % 7),
        i % 3 ? '#e3b479' : '#c5905c',
        ball,
        1,
        -0.32,
      );
    } else if (i % 3 === 0) {
      for (let n = 0; n < 3; ++n)
        p.part(
          px + n * 0.46,
          0.5,
          pz + n * 0.34,
          0.4,
          0.55 + ((i + n) % 3) * 0.31,
          0.43,
          n ? '#8d8649' : '#a29961',
          ball,
        );
    } else {
      const size = 0.4 + (i % 8) * 0.25;
      p.part(px, 0.16, pz, size * 1.25, size * 0.82, size, i % 2 ? '#ac7950' : '#875d44', ball, 1, i);
      p.part(px + size, 0.1, pz + size * 0.7, size * 0.7, size * 0.48, size * 0.65, '#bd895c', ball);
    }
  }
  for (const offset of [-1.7, 1.7]) p.part(-w - 61, 0.03, offset, 98, 0.05, 0.75, '#b38459');
  // Вентиляционные оголовки за контуром разреза.
  for (const u of [-9, 5, 10]) {
    p.part(u, 1.5, -d - 6, 3.4, 3, 3.4, '#6c7771');
    for (let j = 0; j < 4; ++j) p.part(u, 1.1 + j * 0.48, -d - 4.27, 3, 0.18, 0.1, '#2d3838');
    p.part(u, 3.2, -d - 6, 4, 0.41, 4, '#949883');
  }
  const surface = p.finish();
  surface.position.y = entrance.height;
  const cut = terrainRing('#80664f');
  const ground = terrainRing('#bb9c70');
  group.add(surface, cut, ground);
  group.userData = { cut, ground, surfaceHeight: entrance.height, horizon: [-w - 200, -d - 200, w + 200, d + 200] };
  positionBunkerSection(group.userData, b, entrance);
  return group;
}

const overviewY = (b, floor) => b.levels[floor].height * overviewHeight / b.floorHeight;

function padPaint(parts, x, z, width) {
  for (const side of [-1, 1])
    parts.part(x + side * width * 0.21, 0.06, z, width * 0.11, 0.04, width * 0.86, '#fff1b4');
  parts.part(x, 0.06, z, width * 0.44, 0.04, width * 0.10, '#fff1b4');
}

function overviewRoof(b, floor, helipad) {
  const profile = towerProfile(b, true);
  const height = overviewY(b, floor);
  const vertices = [], colors = [], color = new T.Color('#596873');
  for (let i = 0; i < 4 * profile.bays; ++i) {
    vertices.push(0, height, 0,
      ...towerCorner(profile, i + 1, floor, height).toArray(),
      ...towerCorner(profile, i, floor, height).toArray());
    for (let j = 0; j < 3; ++j) colors.push(color.r, color.g, color.b);
  }
  const roof = new T.Group();
  roof.add(coloredMesh(vertices, colors));
  if (!helipad) return roof;

  const sx = 2 * profile.halfX / b.width, sz = 2 * profile.halfZ / b.height;
  const x = (helipad.x - (b.width - 1) / 2) * sx;
  const z = (helipad.z - (b.height - 1) / 2) * sz;
  const p = new Parts();
  p.part(x, 0.021, z, helipad.width * sx, 0.036, helipad.depth * sz, '#384951');
  padPaint(p, x, z, helipad.depth * sz * 0.8);
  const markings = p.finish();
  markings.position.y = height;
  markings.rotation.y = floor * overviewTwist;
  roof.add(markings);
  const center = new T.Vector3(x, 0.039, z).applyAxisAngle(T.Object3D.DEFAULT_UP, markings.rotation.y);
  roof.userData.helipad = { center: center.add(markings.position), scale: Math.min(sx, sz) };
  return roof;
}

function overviewEntrance(b, floor) {
  const w = 7.6 * (floor.right - floor.left) / b.width;
  const d = 4.7 * (floor.bottom - floor.top) / b.height;
  const x = 7.6 * ((floor.left + floor.right) / (2 * b.width) - 0.5);
  const z = 4.7 * ((floor.top + floor.bottom) / (2 * b.height) - 0.5);
  const p = new Parts();
  p.part(x, 0.32, z, w, 0.64, d, '#888c81');
  p.part(x, 0.67, z, w + 0.14, 0.12, d + 0.13, '#bbb5a3');
  return p.finish();
}

function overview(b, helipad) {
  const group = new T.Group(),
    base = new Parts();
  group.userData.levels = [];
  for (let f = 0; f < b.floors; ++f) {
    let level;
    const role = b.levels[f].role;
    if (role === FloorRole.Roof) level = overviewRoof(b, f, helipad);
    else if (role === FloorRole.Entrance) {
      level = overviewEntrance(b, b.levels[f]);
      level.position.y = overviewY(b, f);
    } else if (b.tower) level = tower(b, f, true);
    else {
      const p = new Parts();
      p.part(0, 0.68, 0, 7.6, 1.23, 4.7, b.clinical ? '#99b3ae' : '#656963');
      p.part(0, 0.05, 0, 7.74, 0.12, 4.84, '#afb2ad');
      if (b.bunker) {
        for (const side of [-1, 1]) {
          p.part(0, 0.7, side * 2.36, 7.6, 0.86, 0.12, '#3e4442');
          for (let j = -3; j <= 3; j += 2) p.part(j, 0.68, side * 2.43, 0.17, 1.2, 0.14, '#9e9d8e');
          p.part(side * 4.34, 0.67, 0, 1.05, 1.35, 5.1, f % 2 ? '#b1744d' : '#95583f');
        }
      } else
        for (const side of [-1, 1]) {
          for (let j = -4; j <= 4; ++j) p.part(j * 0.81, 0.69, side * 2.36, 0.63, 0.74, 0.08, '#425967');
          for (let j = -2; j <= 2; ++j) p.part(side * 3.81, 0.69, j * 0.84, 0.08, 0.74, 0.65, '#425967');
        }
      level = p.finish();
      level.position.y = overviewY(b, f);
    }
    level.traverse((o) => {
      if (!o.isMesh || o.userData.ownMaterial) return;
      o.material = o.material.clone();
      o.userData.ownMaterial = true;
    });
    group.userData.levels.push(level);
    group.add(level);
  }
  if (b.bunker) {
    base.part(0, overviewY(b, 0) - 0.23, 0, 9.8, 0.46, 5.15, '#774d3b');
    const surface = overviewY(b, b.levels.findIndex(({ role }) => role === FloorRole.Entrance));
    base.part(0, surface - 0.12, 0, 9.86, 0.24, 5.26, '#d09a62');
  } else base.part(0, -0.23, 0, 8.5, 0.45, 7, '#515c65');
  group.add(base.finish());
  return group;
}

// Самостоятельный пояс фасада между двумя плитами. За стеклом нижних
// этажей достаточно простенков и перекрытий, мебель видна только в разрезе.
function hospitalFacade(b, floor) {
  const parts = new Parts(),
    H = b.floorHeight;
  const trim = '#c0d1cc';
  const wall = '#769896';
  const cx = (b.width - 1) / 2,
    cz = (b.height - 1) / 2;
  parts.part(cx, -0.22, cz, b.width + 0.28, 0.44, b.height + 0.28, trim);
  for (const alongX of [true, false])
    for (const side of [-1, 1]) {
      const length = alongX ? b.width : b.height;
      const edge = alongX ? cz + (side * b.height) / 2 : cx + (side * b.width) / 2;
      function panel(u, y, offset, w, h, d, color) {
        const v = edge + side * offset;
        if (alongX) parts.part(u, y, v, w, h, d, color);
        else parts.part(v, y, u, d, h, w, color);
      }
      panel((length - 1) / 2, H / 2 - 0.22, -0.24, length, H - 0.44, 0.46, wall);
      const bays = Math.round(length / 3.1),
        span = length / bays;
      for (let j = 0; j < bays; ++j) {
        const lit = (j * 19 + floor * 7 + side * 3 + 11 + j * floor * 5 + (alongX ? 7 : 2)) % 17 < 3;
        const glass = lit ? '#dcb989' : (j + floor) % 3 ? '#41617c' : '#567994';
        const x = (j + 0.5) * span - 0.5;
        panel(x, 2.45, 0.01, span - 0.22, 2.75, 0.1, glass);
        panel(x - span / 2, 2.28, 0.07, 0.13, H - 0.43, 0.16, trim);
      }
      if (!alongX)
        for (const { at: [x, z, f], kind } of b.landmarks) {
          if (kind !== 0 || f !== floor || x !== (side < 0 ? 0 : b.width - 1)) continue;
          panel(z, 1.33, 0.2, 1.0, 2.66, 0.4, '#263f4e');
          panel(z, 2.8, 0.8, 2.05, 0.18, 1.5, trim);
        }
    }
  return parts.finish();
}
const equipmentTile = { desk: 3, bed: 4, crate: 5, plant: 6, labBench: 19, cabinet: 20, counter: 21, sofa: 12, table: 13 };

function equipmentBase(p, x, z, width, finish) {
  for (const side of [-1, 1])
    p.part(x + side * (width / 2 - 0.12), 0.35, z, 0.12, 0.7, 0.68, '#5e6870');
  p.part(x, 0.77, z, width, 0.14, 0.9, finish);
}

function equipmentDisplay(p, x, y, z, width, height, frame, screen) {
  p.part(x, y, z, width, height, 0.09, frame);
  p.part(x, y, z + 0.049, width - 0.09, height - 0.08, 0.014, screen);
}

function officeWorkstation(p, x, z, width) {
  equipmentBase(p, x, z, width, '#baa68f');
  p.part(x, 0.94, z - 0.16, 0.12, 0.22, 0.11, '#33424b');
  p.part(x, 0.855, z - 0.12, 0.39, 0.035, 0.26, '#465760');
  equipmentDisplay(p, x, 1.28, z - 0.19, 0.81, 0.52, '#283842', '#537e96');
  p.part(x - 0.17, 1.33, z - 0.13, 0.25, 0.23, 0.014, '#85a9b5');
  p.part(x + 0.12, 1.35, z - 0.13, 0.25, 0.035, 0.014, '#91bdc3');
  p.part(x, 0.865, z + 0.19, 0.48, 0.042, 0.19, '#3e4e58');
  p.part(x + 0.33, 0.87, z + 0.18, 0.12, 0.066, 0.16, '#435762', ball);
  const towerX = x + width * 0.29;
  p.part(towerX, 0.31, z - 0.06, 0.25, 0.54, 0.42, '#313e47');
  p.part(towerX, 0.47, z + 0.154, 0.075, 0.024, 0.012, '#7dbdb3');
  p.part(x - width * 0.18, 0.39, z + 0.27, 0.43, 0.12, 0.32, '#3c5664');
  p.part(x - width * 0.18, 0.65, z + 0.43, 0.43, 0.5, 0.08, '#577383');
}

function equippedHospitalBed(p, x, z, width, clinical) {
  equipmentBase(p, x, z, width, '#b0c9c4');
  p.part(x, 0.94, z, width, 0.21, 0.85, '#e1e9e2');
  p.part(x - width * 0.27, 1.09, z, width * 0.31, 0.12, 0.65, '#f3eadc');
  p.part(x + width * 0.16, 1.07, z, width * 0.55, 0.08, 0.82, '#73abae');
  const head = x - width * 0.39;
  p.part(head, 1.08, z, 0.09, 0.64, 0.84, '#b0c9c4');
  if (!clinical) return;
  const monitor = head + 0.11;
  p.part(monitor, 1.35, z + 0.26, 0.06, 0.34, 0.09, '#96b5bc');
  equipmentDisplay(p, monitor, 1.67, z + 0.25, 0.39, 0.34, '#d1dedc', '#294a55');
  p.part(monitor, 1.69, z + 0.31, 0.22, 0.026, 0.014, '#92d9ae');
  p.part(monitor, 1.72, z + 0.31, 0.025, 0.092, 0.014, '#92d9ae');
  const infusion = x + width * 0.28;
  p.part(infusion, 1.03, z - 0.36, 0.055, 2.06, 0.055, '#96b5bc', tube);
  p.part(infusion, 2.02, z - 0.36, 0.25, 0.043, 0.052, '#96b5bc');
  p.part(infusion - 0.106, 1.85, z - 0.36, 0.14, 0.28, 0.105, '#c5e0dc');
  p.part(infusion - 0.106, 1.82, z - 0.296, 0.09, 0.062, 0.014, '#77adb1');
}

function laboratoryBench(p, x, z, width) {
  equipmentBase(p, x, z, width, '#bdc8b7');
  p.part(x + width * 0.29, 0.36, z - 0.01, width * 0.32, 0.63, 0.68, '#5b7a76');
  p.part(x + width * 0.29, 0.54, z + 0.34, width * 0.23, 0.045, 0.03, '#a7b3a5');
  const optics = x - width * 0.24;
  p.part(optics, 0.89, z + 0.05, 0.32, 0.1, 0.39, '#75a9a0');
  p.part(optics, 1.07, z - 0.08, 0.14, 0.29, 0.12, '#425c61');
  p.part(optics, 1.08, z + 0.05, 0.24, 0.065, 0.19, '#425c61');
  p.part(optics, 1.23, z + 0.005, 0.115, 0.29, 0.115, '#dbe2d5', tube, 1, 0, -0.46);
  p.part(optics, 1.35, z - 0.06, 0.145, 0.065, 0.145, '#354a50', tube);
  const rack = x + width * 0.25;
  p.part(rack, 0.887, z + 0.17, 0.34, 0.085, 0.18, '#786957');
  for (const [offset, color] of [[-0.11, '#a2d4c3'], [0, '#d8a969'], [0.11, '#72b0b4']])
    p.part(rack + offset, 1.01, z + 0.17, 0.067, 0.24, 0.067, color, tube);
  p.part(rack, 1.01, z - 0.19, 0.33, 0.33, 0.29, '#d3dccd');
  p.part(rack, 1.04, z - 0.039, 0.15, 0.09, 0.014, '#578a83');
}

function pottedPlant(p, x, z) {
  p.part(x, 0.28, z, 0.57, 0.55, 0.57, '#b0876b', tube);
  p.part(x, 0.8, z, 0.105, 1, 0.1, '#6b6346');
  for (let j = 0; j < 5; j++)
    p.part(x + Math.cos(j * 2.4) * 0.23, 1.03 + j * 0.12, z + Math.sin(j * 2.4) * 0.23,
      0.38, 0.48, 0.34, j % 2 ? '#50795a' : '#6d8957', ball);
}

function seatedFurniture(p, x, z, width, sofa) {
  if (sofa) {
    p.part(x, 0.38, z, width, 0.68, 0.86, '#a98b71');
    p.part(x, 0.82, z - 0.31, width, 0.57, 0.23, '#b8a187');
  } else {
    equipmentBase(p, x, z, width, '#a88e75');
    p.part(x, 0.87, z, width * 0.46, 0.032, 0.35, '#6d7f7d');
  }
}

function cabinet(p, x, z) {
  p.part(x, 1.24, z, 0.82, 2.48, 0.75, '#677d79');
  for (const offset of [-0.19, 0.19]) {
    p.part(x + offset, 1.28, z + 0.38, 0.36, 2.29, 0.035, '#879893');
    p.part(x + offset * 0.27, 1.17, z + 0.41, 0.035, 0.25, 0.035, '#d6d3bc');
  }
}

function counter(p, x, z, width) {
  p.part(x, 0.51, z, width - 0.08, 1.02, 0.72, '#778d90');
  p.part(x, 1.06, z, width, 0.11, 0.86, '#b3c4c0');
  p.part(x, 1.155, z + 0.12, width * 0.42, 0.075, 0.33, '#526c75');
}

function drawFixture(p, tile, center, z, width, clinical) {
  switch (tile) {
    case equipmentTile.desk: officeWorkstation(p, center, z, width); break;
    case equipmentTile.bed: equippedHospitalBed(p, center, z, width, clinical); break;
    case equipmentTile.labBench: laboratoryBench(p, center, z, width); break;
    case equipmentTile.cabinet: cabinet(p, center, z); break;
    case equipmentTile.counter: counter(p, center, z, width); break;
    case equipmentTile.sofa: seatedFurniture(p, center, z, width, true); break;
    case equipmentTile.table: seatedFurniture(p, center, z, width, false); break;
    case equipmentTile.crate:
      p.part(center, 0.53, z, 0.9, 1.02, 0.92, '#939281');
      p.part(center, 0.62, z, 0.95, 0.08, 0.96, '#696f68');
      break;
    case equipmentTile.plant: pottedPlant(p, center, z); break;
  }
}

function drawFloorFixtures(parts, layout, floor) {
  for (const { at: [x, z, f], tile, width, facing } of layout.fixtures) {
    if (f !== floor) continue;
    const vertical = facing % 2 !== 0;
    const offset = (width - 1) / 2;
    const centerX = x + (vertical ? 0 : offset), centerZ = z + (vertical ? offset : 0);
    const angle = facing * Math.PI / 2;
    const cos = [1, 0, -1, 0][facing], sin = [0, 1, 0, -1][facing];
    const oriented = {
      part(px, y, pz, w, h, d, color, shape, opacity, yaw = 0, pitch = 0) {
        parts.part(centerX + px * cos + pz * sin, y, centerZ - px * sin + pz * cos,
          w, h, d, color, shape, opacity, angle + yaw, pitch);
      },
    };
    drawFixture(oriented, tile, 0, 0, width - 0.12, layout.clinical);
  }
}
// Один и тот же разрез показывает исходящий марш и марш в проёме нижней плиты.
function staircase(p, b, well, base) {
  const [x, entry, dir] = well,
    run = b.stairRun,
    steps = b.risers / 2,
    half = b.floorHeight / 2;
  const z = (depth) => entry + dir * depth;
  const tread = b.bunker ? '#838e87' : '#bab5a7',
    metal = '#435c64',
    edge = '#dfb959',
    rail = '#cbd3ca';
  function beam(lane, d1, y1, d2, y2, thickness, color) {
    const dz = z(d2) - z(d1),
      dy = y2 - y1;
    p.part(
      x + lane,
      base + (y1 + y2) / 2,
      (z(d1) + z(d2)) / 2,
      thickness,
      thickness,
      Math.hypot(dz, dy),
      color,
      cube,
      1,
      0,
      -Math.atan2(dy, dz),
    );
  }
  for (const returning of [false, true]) {
    const lane = returning ? 1 : -1,
      start = returning ? half : 0;
    const depth = (t) => (returning ? run + 0.5 - run * t : 0.5 + run * t);
    for (let i = 0; i < steps; i++) {
      const d = depth((i + 0.5) / steps),
        top = start + ((i + 1) * half) / steps,
        deep = run / steps;
      p.part(x + lane, base + top - 0.17, z(d), 1.92, 0.34, deep + 0.015, tread);
      p.part(
        x + lane,
        base + top + 0.012,
        z(d + (returning ? 1 : -1) * (deep / 2 - 0.055)),
        1.9,
        0.024,
        0.1,
        edge,
      );
    }
    for (const side of [-0.92, 0.92]) {
      const line = lane + side;
      beam(line, depth(0), start - 0.16, depth(1), start + half - 0.16, 0.18, metal);
      beam(line, depth(0), start + 1.48, depth(1), start + half + 1.48, 0.085, rail);
      beam(line, depth(0), start + 0.76, depth(1), start + half + 0.76, 0.055, metal);
      for (const t of [0, 0.5, 1])
        p.part(x + line, base + start + t * half + 0.72, z(depth(t)), 0.08, 1.52, 0.08, metal);
    }
  }
  p.part(x, base + half - 0.16, z(run + 1), 3.97, 0.32, 1.05, tread);
  p.part(x, base + half + 1.48, z(run + 1.48), 3.96, 0.085, 0.085, rail);
  for (const lane of [-1.94, 0, 1.94])
    p.part(x + lane, base + half + 0.73, z(run + 1.48), 0.08, 1.5, 0.08, metal);
  // При скрытой верхней плите оставляем видимым порог, к которому приходит марш.
  if (base === 0) p.part(x + 1, b.floorHeight - 0.16, entry, 1.97, 0.32, 1.0, tread);
}
function stairOpening(p, b, well, f) {
  const [x, entry, dir, first, last] = well,
    z = (d) => entry + dir * d,
    end = b.stairRun + 1.5,
    metal = '#53676a';
  // Ограждаем края проёма со стороны комнат; вход со стороны коридора открыт.
  for (const side of [-2.5, 2.5]) {
    p.part(x + side, 0.12, z((end + 0.5) / 2), 0.18, 0.24, end - 0.5, metal);
    p.part(x + side, 1.48, z((end + 0.5) / 2), 0.085, 0.085, end - 0.5, metal);
    for (let d = 0.5; d <= end; d += 2) p.part(x + side, 0.76, z(d), 0.08, 1.5, 0.08, metal);
  }
  p.part(x, 1.48, z(end), 5, 0.085, 0.085, metal);
  for (const lane of [-2.5, 0, 2.5]) p.part(x + lane, 0.76, z(end), 0.08, 1.5, 0.08, metal);
  if (f > first) staircase(p, b, well, b.levels[f - 1].height - b.levels[f].height);
  if (f < last) staircase(p, b, well, 0);
  // На крайних этажах одна из дорожек заканчивается, проём закрыт перилами.
  if (f === first || f === last) {
    const lane = f === first ? 1 : -1;
    p.part(x + lane, 1.48, z(0.5), 2, 0.09, 0.09, metal);
    for (const offset of [-0.96, 0.96]) p.part(x + lane + offset, 0.75, z(0.5), 0.09, 1.5, 0.09, metal);
  }
}
function floorModel(b, f) {
  const p = new Parts(),
    w = b.width,
    h = b.height,
    base = f * w * h;
  const { left, top, right, bottom, role } = b.levels[f];
  const roof = role === FloorRole.Roof;
  drawFloorFixtures(p, b, f);
  for (const well of b.wells)
    if (f >= well[3] && f <= well[4]) stairOpening(p, b, well, f);
  for (let y = top; y < bottom; y++)
    for (let x = left; x < right; x++) {
      let idx = base + y * w + x,
        t = b.tiles[idx],
        outer = x === left || y === top || x === right - 1 || y === bottom - 1;
      if (t === 15 || t === 16 || t === 17) continue;
      const corridor = Math.abs(y - Math.floor(h / 2)) < 3;
      const floorColors =
        b.bunker
          ? ['#79827c', '#828984']
          : corridor
            ? ['#bcb8b2', '#c6c0b9']
            : x < w / 3
              ? ['#bca48c', '#c3ab93']
              : ['#bfb7ae', '#c8bfb4'];
      const tileColor = t === 10 ? '#9a875e' : t === 18 ? '#52616c' : roof ? '#89949d' : floorColors[(x + y) % 2];
      p.part(x, -0.21, y, 0.995, 0.42, 0.995, tileColor);
      if (t === 1 || t === 2) {
        if (roof && outer) {
          p.part(x, 0.22, y, 1, 0.44, 1, '#57616c');
          p.part(x, 0.83, y, 0.99, 0.075, 0.99, '#c7ccd0');
          if ((x + y) % 3 === 0) p.part(x, 0.62, y, 0.08, 0.45, 0.08, '#566371');
          continue;
        }
        let front = x === w - 1 || y === h - 1,
          height = outer ? (front ? 0.85 : 2.1) : 1.9;
        let wallColor = b.bunker ? '#777e79' : outer ? '#b8bdbe' : '#c6bdb2';
        if (t === 2) {
          p.part(x, height / 2, y, 1, height, 1, '#8aaaba', cube, 0.28);
          p.part(x, height, y, 1, 0.11, 1, '#72828c');
          p.part(x, height / 2, y, 0.1, height, 0.1, '#6a7b86');
        } else {
          p.part(x, height / 2, y, 1, height, 1, wallColor);
          p.part(x, height + 0.025, y, 1.005, 0.06, 1.005, '#e1d8c8');
          p.part(x, 0.15, y, 1.02, 0.23, 1.02, '#8f8980');
        }
      } else if (t === 14) {
        p.part(x, 1, y, 1, 2, 1, '#797c7c');
        for (const side of [-1, 1]) p.part(x + side * 0.18, 0.94, y + 0.51, 0.34, 1.7, 0.035, '#aaaead');
        p.part(x, 1.94, y + 0.52, 0.35, 0.1, 0.04, '#c7ebac');
      } else if (t === 8) {
        for (const offset of [-0.25, 0, 0.25]) p.part(x + offset, 0.02, y, 0.09, 0.04, 0.86, '#e1bd6e');
      } else if (t === 7) {
        const acrossX = b.portals.has(idx);
        for (const s of [-1, 1])
          p.part(x + (acrossX ? 0 : s * 0.46), 0.9, y + (acrossX ? s * 0.46 : 0),
            acrossX ? 0.22 : 0.06, 1.8, acrossX ? 0.06 : 0.22, '#977e64');
        p.part(x, 1.78, y, acrossX ? 0.22 : 1, 0.13, acrossX ? 1 : 0.22, '#aa8c70');
      }
    }
  return p.finish();
}
const boardFace = new T.PlaneGeometry(1, 1);
const unlitBoard = new T.MeshBasicMaterial({ color: '#283134' });
const signMaterials = new Map();

function signMaterial(text, exit) {
  if (signMaterials.has(text)) return signMaterials.get(text);
  const canvas = document.createElement('canvas');
  canvas.width = 256;
  canvas.height = 76;
  const ctx = canvas.getContext('2d');
  ctx.fillStyle = exit ? '#075440' : '#273b51';
  ctx.fillRect(0, 0, canvas.width, canvas.height);
  ctx.strokeStyle = '#e0f9ee';
  ctx.lineWidth = 3;
  ctx.strokeRect(5, 5, 246, 66);
  ctx.fillStyle = '#f1fff8';
  ctx.font = 'bold 34px system-ui, sans-serif';
  ctx.textAlign = 'center';
  ctx.textBaseline = 'middle';
  ctx.fillText(text, 128, 40, 232);
  const texture = new T.CanvasTexture(canvas);
  texture.colorSpace = T.SRGBColorSpace;
  const material = new T.MeshBasicMaterial({ map: texture, toneMapped: false });
  signMaterials.set(text, material);
  return material;
}

function buildLandmarks(layout, floor, deck) {
  const exitBoards = new Map(), frames = new Parts();
  for (const { at: [x, z, f], kind, facing, number, street, streetReference } of layout.landmarks) {
    if (f !== floor) continue;
    const exit = kind === 0;
    const floorText = floorLabel({ number });
    const text = exit ? (street ? 'ВЫХОД · УЛИЦА' : 'ВЫХОД')
      : kind === 2 ? 'КРЫША · ' + floorText
      : streetReference === undefined ? 'ЭТАЖ ' + floorText : `${floorText} · УЛИЦА ${streetReference}`;
    const acrossX = facing % 2 === 0, width = exit || streetReference !== undefined ? 1.28 : 0.95;
    const y = exit ? 2.2 : 2.34;
    frames.part(x, y, z, acrossX ? 0.12 : width, 0.32, acrossX ? width : 0.12, '#293742');
    const material = signMaterial(text, exit);
    const face = new T.Mesh(boardFace, material);
    face.userData.lit = material;
    face.scale.set(width, 0.3, 1);
    face.position.set(x + [0.064, 0, -0.064, 0][facing], y, z + [0, 0.064, 0, -0.064][facing]);
    face.rotation.y = [Math.PI / 2, 0, -Math.PI / 2, Math.PI][facing];
    deck.add(face);
    exitBoards.set((f * layout.height + z) * layout.width + x, [face]);
  }
  deck.add(frames.finish());
  return exitBoards;
}

function findHelipad(b, floor) {
  if (floor < 0) return null;
  const start = floor * b.width * b.height;
  let left = b.width, top = b.height, right = -1, bottom = -1;
  for (let z = 0; z < b.height; ++z)
    for (let x = 0; x < b.width; ++x)
      if (b.tiles[start + z * b.width + x] === 18) {
        left = Math.min(left, x);
        right = Math.max(right, x);
        top = Math.min(top, z);
        bottom = Math.max(bottom, z);
      }
  if (right < 0) return null;
  return { x: (left + right) / 2, z: (top + bottom) / 2, width: right - left + 1, depth: bottom - top + 1 };
}

function addRoofHelicopter(deck, helipad) {
  if (!helipad) return null;
  const { x, z, width, depth } = helipad;
  const heli = helicopter(), paint = new Parts();
  heli.position.set(x, 0, z);
  heli.scale.setScalar(Math.min(width, depth) * 0.28);
  padPaint(paint, x, z, depth * 0.63);
  for (const side of [-1, 1]) {
    paint.part(x, 0.032, z + side * (depth / 2 - 0.27), width - 0.4, 0.032, 0.19, '#fff1b4');
    paint.part(x + side * (width / 2 - 0.27), 0.032, z, 0.19, 0.032, depth - 0.4, '#fff1b4');
  }
  deck.add(heli, paint.finish());
  return heli;
}

function lines(data, color, opacity) {
  const geo = new T.BufferGeometry();
  geo.setAttribute('position', new T.Float32BufferAttribute(data, 3));
  const mesh = new T.LineSegments(geo, new T.LineBasicMaterial({ color, transparent: true, opacity }));
  mesh.userData.ownGeometry = mesh.userData.ownMaterial = true;
  return mesh;
}
export class Scenery {
  constructor(onPick) {
    this.main = canvasView(document.querySelector('#viewport'), true);
    this.side = canvasView(document.querySelector('#overview'), false);
    this.controls = new OrbitControls(this.main.camera, this.main.renderer.domElement);
    Object.assign(this.controls, {
      enableDamping: true,
      minZoom: 0.5,
      maxZoom: 16,
      maxPolarAngle: Math.PI * 0.465,
    });
    this.controls.addEventListener('change', () => {
      this.redraw = true;
    });
    this.actors = new Map();
    this.detailed = false;
    this.frameTime = 1 / 60;
    this.simplifyFor = 0;
    this.highlight = new T.Group();
    this.main.scene.add(this.highlight);
    const canvas = this.main.renderer.domElement;
    let down;
    canvas.onpointerdown = (e) => {
      down = [e.clientX, e.clientY];
    };
    canvas.onpointerup = (e) => {
      if (!down || Math.hypot(e.clientX - down[0], e.clientY - down[1]) > 5) return;
      const r = canvas.getBoundingClientRect(),
        ray = new T.Raycaster();
      ray.setFromCamera(
        new T.Vector2(((e.clientX - r.left) / r.width) * 2 - 1, (-(e.clientY - r.top) / r.height) * 2 + 1),
        this.main.camera,
      );
      const hit = ray.intersectObjects(
        [...this.actors.values()].map((a) => a.root),
        true,
      )[0];
      if (hit) {
        let node = hit.object;
        while (node && node.userData.agent === undefined) node = node.parent;
        if (node) onPick(node.userData.agent);
      }
    };
    this.observer = new ResizeObserver(() => this.resize());
    this.observer.observe(this.main.host);
    this.observer.observe(this.side.renderer.domElement);
  }
  async load() {
    const manifest = await (await fetch('./characters/manifest.json')).json(),
      loader = new GLTFLoader();
    this.models = await Promise.all(manifest.map((file) => Promise.all(['lod/', ''].map(async (folder) => {
      const { scene, animations } = await loader.loadAsync('./characters/' + folder + file);
      const bounds = new T.Box3().setFromObject(scene);
      const clips = Object.fromEntries(animations.map((clip) => [clip.name, clip]));
      return { scene, clips, scale: 2.25 / (bounds.max.y - bounds.min.y) };
    }))));
  }
  reset(b) {
    this.b = b;
    this.floor = 0;
    this.hazardKey = null;
    this.helicopterProgress = 0;
    this.clearActors();
    this.clearOverlay();
    for (const group of [this.stack, this.district, this.buildingModel, this.chopper])
      if (group) disposeGroup(group);
    this.stack = new T.Group();
    this.main.scene.add(this.stack);
    const underground = b.bunker;
    this.controls.maxPolarAngle = underground ? 0.65 : Math.PI * 0.465;
    this.main.scene.fog = underground ? new T.Fog('#e1b888', 295, 435) : new T.Fog('#394759', 186, 292);
    const site = underground ? desert(b) : surroundings(b);
    site.traverse((o) => {
      o.castShadow = o.receiveShadow = false;
    });
    this.district = underground ? new T.Group() : site.clone();
    this.district.scale.set(0.09, 0.075, 0.09);
    this.district.position.y = -0.6;
    this.district.rotation.y = Math.PI / 2;
    site.position.set((b.width - 1) / 2, underground ? 0 : -1.35, (b.height - 1) / 2);
    this.stack.add(site);
    this.terrain = underground ? site.userData : null;
    this.roofFloor = b.levels.findIndex(({ role }) => role === FloorRole.Roof);
    const helipad = findHelipad(b, this.roofFloor);
    this.buildingModel = overview(b, helipad);
    this.overviewHelipad = this.buildingModel.userData.levels[this.roofFloor]?.userData.helipad;
    this.chopper = helicopter();
    this.chopper.visible = false;
    this.side.scene.add(this.district, this.buildingModel, this.chopper);
    this.side.scene.fog = new T.Fog('#354052', 19, 43);

    this.exterior = new T.Group();
    this.exterior.position.set((b.width - 1) / 2, 0, (b.height - 1) / 2);
    this.stack.add(this.exterior);
    const plinth = new Parts();
    if (!underground) plinth.part(0, -0.86, 0, b.width + 3, 0.9, b.height + 3, '#838c92');
    this.exterior.add(plinth.finish());
    this.roofHelicopter = null;
    this.levels = Array.from({ length: b.floors }, (_, f) => {
      const deck = floorModel(b, f),
        shell = f === this.roofFloor || underground ? new T.Group() : b.tower ? tower(b, f) : hospitalFacade(b, f);
      deck.position.y = b.levels[f].height;
      this.stack.add(deck);
      if (b.tower) this.exterior.add(shell);
      else {
        shell.position.y = deck.position.y;
        this.stack.add(shell);
      }
      if (f === this.roofFloor) this.roofHelicopter = addRoofHelicopter(deck, helipad);
      return { deck, shell, exitBoards: buildLandmarks(b, f, deck) };
    });
    if (this.overviewHelipad)
      this.chopper.scale.setScalar(this.roofHelicopter.scale.y * this.overviewHelipad.scale);
    const mid = (overviewY(b, 0) + overviewY(b, b.floors - 1)) / 2;
    this.side.camera.position.set(13, mid + (underground ? 6 : 8), 18);
    this.side.camera.lookAt(0, mid, 0);
  }
  selectFloor(level) {
    this.floor = level;
    this.wellFocus = 0;
    const floor = this.b.levels[level];
    this.stack.position.y = -floor.height;
    if (this.terrain) positionBunkerSection(this.terrain, this.b, floor);
    // Приводим оболочку к локальным осям выбранной плиты. Координаты
    // лестниц, маршрутов и агентов остаются в системе отсчёта этажа.
    this.exterior.rotation.y = this.b.tower ? -level * twist : 0;
    this.levels.forEach(({ deck, shell }, f) => {
      deck.visible = f === level;
      shell.visible = f < level;
      this.buildingModel.userData.levels[f].traverse((o) => {
        if (o.isMesh) o.material.emissive.set(f === level ? '#7350cf' : '#000000');
      });
    });
    this.frameBuilding();
  }
  frameBuilding() {
    const { left, top, right, bottom, height, role } = this.b.levels[this.floor];
    const hut = role === FloorRole.Entrance;
    const cx = (left + right - 1) / 2, cz = (top + bottom - 1) / 2;
    this.controls.target.set(cx, this.terrain ? 0 : -height * 0.27, cz);
    this.main.camera.position
      .copy(this.controls.target)
      .add(hut ? new T.Vector3(-22, 52, 29)
        : this.terrain ? new T.Vector3(-46, 233, 99) : new T.Vector3(-67, 121, 155));
    this.main.camera.zoom = 1;
    this.controls.update();
    this.resize();
  }
  graphLayer(floor) {
    const b = this.b,
      area = b.width * b.height,
      data = [];
    const project = (c) => [c % b.width, Math.floor(c / b.width) % b.height, Math.floor(c / area)];
    for (let i = 0; i < b.edges.length; i += 2) {
      const a = project(b.edges[i]),
        n = project(b.edges[i + 1]);
      if (!this.visibleEdge(a, n)) continue;
      for (const pt of [a, n]) data.push(pt[0], this.surface(pt) + 0.18, pt[1]);
    }
    floor.graph = lines(data, 0x385ac2, 0.57);
    floor.deck.add(floor.graph);
  }
  cellIndex([x, z, f]) {
    return (f * this.b.height + z) * this.b.width + x;
  }
  surface(pt) {
    return this.b.levels[pt[2]].height - this.b.levels[this.floor].height +
      this.b.rises[this.cellIndex(pt)] / this.b.risers * this.b.floorHeight;
  }
  onCut(pt) {
    return pt[2] === this.floor || (pt[2] === this.floor - 1 && this.b.tiles[this.cellIndex(pt)] === 16);
  }
  visibleEdge(a, b) {
    return (this.onCut(a) && this.onCut(b)) || (a[2] !== b[2] && Math.min(a[2], b[2]) === this.floor);
  }
  focusStair() {
    const wells = this.b.wells.filter((well) => this.floor >= well[3] && this.floor <= well[4]);
    if (!wells.length) return;
    const [x, y, dir] = wells[this.wellFocus++ % wells.length];
    const center = new T.Vector3(x, 1.7, y + (dir * (this.b.stairRun + 1)) / 2);
    this.main.camera.position.copy(center).add(new T.Vector3(-15, 19, -dir * 24));
    this.controls.target.copy(center);
    this.main.camera.zoom = Math.min(this.controls.maxZoom, this.main.camera.top / 6.7);
    this.main.camera.updateProjectionMatrix();
    this.controls.update();
  }
  setPlaybackResolution(fast) {
    this.fast = fast;
    const { renderer } = this.main;
    const ratio = Math.min(window.devicePixelRatio, fast ? 1.25 : maxPixelRatio);
    if (ratio !== renderer.getPixelRatio()) renderer.setPixelRatio(ratio);
    this.redraw = true;
  }
  resize() {
    if (!this.b) return;
    this.redraw = this.redrawSide = true;
    const { left, top, right, bottom, role, height: elevation } = this.b.levels[this.floor ?? 0];
    const width = (right - left) * 0.93 + (bottom - top) * 0.38;
    const fullHeight = (bottom - top) * 0.64 + (right - left) * 0.26 + 5;
    const height = fullHeight + (this.terrain ? role === FloorRole.Entrance ? 12 : 20 : elevation * 0.66);
    fit(this.main, width * 1.1, height);
    const preview = this.side.renderer.domElement;
    this.sideVisible = preview.clientWidth > 0 && preview.clientHeight > 0;
    if (this.sideVisible) fit(this.side, 9.4, this.b.floors * 1.35 + 4.3);
  }
  releaseActorModel(a) {
    a.mixer.stopAllAction();
    a.mixer.uncacheRoot(a.root);
    const model = a.root.children[0];
    model.traverse((n) => {
      if (n.isSkinnedMesh) n.skeleton.dispose();
    });
    model.removeFromParent();
  }
  releaseActor(a) {
    this.releaseActorModel(a);
    a.root.removeFromParent();
  }
  clearActors() {
    for (const a of this.actors.values()) this.releaseActor(a);
    this.actors.clear();
  }
  clearOverlay() {
    this.redraw = true;
    while (this.highlight.children.length) disposeGroup(this.highlight.children[0]);
  }
  drawTrail(points, color, height) {
    const data = [];
    for (let i = 1; i < points.length; i++) {
      const from = points[i - 1], to = points[i];
      if (this.visibleEdge(from, to))
        data.push(from[0], this.surface(from) + height, from[1], to[0], this.surface(to) + height, to[1]);
    }
    if (data.length) this.highlight.add(lines(data, color, 1));
  }
  addAgentLayers(parts, detail, flags) {
    if (flags.memory && detail.route.length) {
      const [agentX, agentZ] = detail.route[0];
      for (const index of detail.known) {
        const x = index % this.b.width, z = Math.floor(index / this.b.width) % this.b.height;
        if (Math.abs(agentX - x) > 12 || Math.abs(agentZ - z) > 12) continue;
        parts.part(x, this.surface([x, z, this.floor]) + 0.06, z, 0.34, 0.02, 0.34, '#65d4d7', cube, 0.42);
      }
    }
    if (flags.sight)
      for (const at of detail.visible)
        if (this.onCut(at)) parts.part(at[0], this.surface(at) + 0.17, at[1], 0.86, 0.05, 0.86, '#9b95e2', cube, 0.52);
    if (flags.cone) this.drawGazeSector(detail);
    if (flags.path) {
      this.drawTrail(detail.route, 0x985af1, 0.47);
      for (const at of detail.route)
        if (this.onCut(at)) parts.part(at[0], this.surface(at) + 0.32, at[1], 0.28, 0.22, 0.28, '#9863dc', ball);
    }
    if (flags.history) {
      this.drawTrail(detail.history, 0x4cdac6, 0.25);
      for (const at of detail.history)
        if (this.onCut(at)) parts.part(at[0], this.surface(at) + 0.21, at[1], 0.28, 0.045, 0.28, '#4cdac6');
    }
    if (!flags.search) return;
    for (const [i, at] of detail.search.entries()) {
      const size = i < 32 ? 0.54 : 0.32;
      parts.part(at[0], this.surface(at) + 0.16, at[1], size, 0.06, size, '#baa0fa', cube, 0.66);
    }
    const target = detail.searchTarget;
    if (target && this.onCut(target))
      parts.part(target[0], this.surface(target) + 0.52, target[1], 0.56, 0.56, 0.56, '#ffd083', ball);
  }
  drawGazeSector(detail) {
    const at = detail.route[0];
    if (!at || !this.onCut(at)) return;
    const [x, z] = at, y = this.surface(at) + 0.27;
    const radius = detail.sightRange / this.b.cellMetres;
    const center = detail.gaze * Math.PI / 4, arc = detail.angle * Math.PI / 180;
    const edge = (step) => {
      const direction = center - arc / 2 + arc * step / 24;
      return [x + radius * Math.cos(direction), y, z + radius * Math.sin(direction)];
    };
    const geometry = [];
    if (detail.angle < 360) geometry.push(x, y, z, ...edge(0), x, y, z, ...edge(24));
    for (let i = 0; i < 24; ++i) geometry.push(...edge(i), ...edge(i + 1));
    this.highlight.add(lines(geometry, 0x7dbad3, 0.6));
  }
  updateHazards(snapshot) {
    if (this.fireSnapshot !== snapshot) {
      const burning = new Map();
      for (const at of snapshot.hazards) {
        if (at[3] !== 2) continue;
        const index = this.cellIndex(at);
        burning.set(index, this.fireStarted?.get(index) ?? snapshot.tick);
      }
      this.fireStarted = burning;
      this.fireSnapshot = snapshot;
      fireTick.value = snapshot.tick;
    }
    const hazards = snapshot.hazards.filter((at) => this.onCut(at));
    const dark = snapshot.dark[this.floor];
    const key = [this.floor, dark, hazards.join(';')].join('/');
    if (key === this.hazardKey) return;
    this.hazardKey = key;
    if (this.hazardLayer) disposeGroup(this.hazardLayer);
    const parts = new Parts();
    const ignitions = [];
    const boards = this.levels[this.floor].exitBoards;
    for (const faces of boards.values())
      for (const face of faces) face.material = dark ? unlitBoard : face.userData.lit;
    for (const at of hazards) {
      const [x, z, , type, smoke, exitBoardOff] = at;
      const y = this.surface(at);
      if (exitBoardOff)
        for (const face of boards.get(this.cellIndex(at)) || []) face.material = unlitBoard;
      if (type === 1) parts.part(x, y + 0.8, z, 1, 1.6, 0.42, '#ba6149');
      if (type === 2) {
        parts.part(x, y, z, 1, 0.84 + ((x + 2 * z) % 5) * 0.1, 1, flameMaterial, flame);
        ignitions.push(this.fireStarted.get(this.cellIndex(at)));
        parts.part(x, y + 0.05, z, 0.77, 0.09, 0.77, '#e95c24', ball, 0.34);
      }
      if (type === 4) parts.part(x, y + 0.38, z, 0.83, 0.76, 0.83, '#9a6249');
      if (type === 5) parts.part(x, y + 0.07, z, 0.94, 0.1, 0.94, '#d65562', cube, 0.52);
      const plume = Math.max(smoke, type === 2 ? 1 : 0);
      if (plume)
        parts.part(x + 0.19, y + (type === 2 ? 3.15 : 1.3) + plume * 0.22, z - 0.16,
          0.63 + plume * 0.25, 0.66 + plume * 0.31, 0.63 + plume * 0.24, '#505760', ball,
          [0.20, 0.32, 0.45][plume - 1]);
    }
    this.hazardLayer = parts.finish(false);
    const flames = this.hazardLayer.children.find((mesh) => mesh.material === flameMaterial);
    if (flames) {
      flames.geometry = flame.clone();
      flames.geometry.setAttribute('ignitionTick', new T.InstancedBufferAttribute(new Float32Array(ignitions), 1));
      flames.userData.ownGeometry = true;
    }
    this.main.scene.add(this.hazardLayer);
  }
  addDensity(parts, snapshot) {
    const bins = new Map();
    for (const [, x, z, , , , , , , owner] of snapshot.people) {
      if (owner !== this.floor) continue;
      const column = Math.floor(x / 4), row = Math.floor(z / 4);
      const key = row * this.b.width + column;
      bins.set(key, (bins.get(key) || 0) + 1);
    }
    for (const [index, count] of bins)
      parts.part((index % this.b.width) * 4 + 1.5, 0.07, Math.floor(index / this.b.width) * 4 + 1.5,
        3.9, 0.035, 3.9, '#3998f3', cube, Math.min(7, count) / 10 + 0.12);
  }
  addTelemetry(parts, flags, telemetry) {
    for (const [x, z, visits, conflicts] of telemetry.cells) {
      const y = this.surface([x, z, this.floor]);
      if (flags.visits && visits)
        parts.part(x, y + 0.09, z, 0.76, 0.03, 0.76, '#42d8ba', cube, Math.min(7, visits) / 10 + 0.12);
      if (flags.heat && conflicts)
        parts.part(x, y + 0.12, z, 0.61, 0.05, 0.61, '#f2a04b', cube, Math.min(7, conflicts) / 10 + 0.12);
    }
    if (flags.exitFlow)
      for (const [x, z, , , evacuated, closed] of telemetry.exits)
        parts.part(x, 0.2 + Math.min(12, evacuated) * 0.05, z,
          0.65, 0.4 + Math.min(12, evacuated) * 0.1, 0.65, closed ? '#ee6663' : '#98e968', cube, 0.8);
  }
  overlay(detail, flags, snapshot, telemetry = null) {
    this.clearOverlay();
    const floor = this.levels[this.floor];
    if (flags.graph && !floor.graph) this.graphLayer(floor);
    if (floor.graph) floor.graph.visible = flags.graph;
    this.main.renderer.toneMappingExposure = snapshot.dark[this.floor] ? 0.34 : 1.16;
    const parts = new Parts();
    this.updateHazards(snapshot);
    if (detail) this.addAgentLayers(parts, detail, flags);
    if (flags.density) this.addDensity(parts, snapshot);
    if (telemetry) this.addTelemetry(parts, flags, telemetry);
    if (parts.items.size) this.highlight.add(parts.finish(false));
  }
  createActor(id, model) {
    const root = new T.Group();
    root.userData.agent = id;
    const actor = { root, model, mixer: new T.AnimationMixer(root), dest: new T.Vector3(), start: new T.Vector3() };
    this.setActorModel(actor, this.detailed);
    this.actors.set(id, actor);
    this.main.scene.add(root);
    return actor;
  }
  setActorModel(actor, detailed) {
    const previous = actor.action;
    const clip = previous?.getClip();
    const phase = clip ? previous.time / clip.duration : 0;
    if (actor.clips) this.releaseActorModel(actor);
    const source = this.models[actor.model][Number(detailed)];
    const model = clone(source.scene);
    model.scale.setScalar(source.scale);
    if (detailed) {
      model.traverse((o) => {
        if (o.isMesh) o.castShadow = true;
      });
    }
    actor.root.add(model);
    actor.clips = source.clips;
    actor.action = null;
    if (clip) this.playActorAction(actor, clip.name, phase);
  }
  playActorAction(actor, name, phase = 0) {
    const previous = actor.action;
    const clip = actor.clips[name];
    if (previous?.getClip() === clip) return;
    const action = actor.mixer.clipAction(clip).reset();
    if (previous) {
      previous.fadeOut(0.12);
      action.fadeIn(0.12);
    }
    if (name === 'SitDown') {
      action.setLoop(T.LoopOnce, 1);
      action.clampWhenFinished = true;
    }
    action.time = phase * clip.duration;
    action.play();
    actor.action = action;
  }
  updateActors(snapshot, teleport) {
    const visible = new Set();
    for (const [id, x, z, elevation, heading, state, model, speed, moving, lowerFloor, upperFloor] of snapshot.people) {
      if (this.floor !== lowerFloor && this.floor !== upperFloor) continue;
      visible.add(id);
      const existing = this.actors.get(id);
      const actor = existing ?? this.createActor(id, model);
      if (existing && !teleport) actor.start.copy(actor.dest);
      actor.dest.set(x, elevation - this.b.levels[this.floor].height, z);
      if (!existing || teleport) actor.start.copy(actor.dest);
      actor.root.rotation.y = [Math.PI / 2, 0, -Math.PI / 2, Math.PI][heading];
      const name = state === 5 ? 'RecieveHit' : moving ? (snapshot.alarm ? 'Run' : 'Walk') : state === 1 ? 'SitDown' : 'Idle';
      this.playActorAction(actor, name);
      actor.mixer.timeScale = moving ? speed / 125 : 1;
    }
    for (const [id, a] of this.actors)
      if (!visible.has(id)) {
        this.releaseActor(a);
        this.actors.delete(id);
      }
    this.updateHelicopter(snapshot.helicopter);
  }
  updateActorDetail(dt) {
    this.frameTime = dt ? T.MathUtils.lerp(this.frameTime, Math.min(dt, 0.1), 0.08) : 1 / 60;
    if (!dt) this.simplifyFor = 0;
    else if (this.frameTime > 1 / 32) this.simplifyFor = 3;
    else if (this.frameTime < 1 / 45) this.simplifyFor = Math.max(0, this.simplifyFor - dt);
    const { camera, renderer } = this.main;
    const height = 2.25 * renderer.getSize(rendererSize).y * camera.zoom / (camera.top - camera.bottom);
    const near = height >= (this.fast ? 62 : 34) - (this.detailed ? 6 : 0);
    const crowded = this.actors.size > (this.detailed ? 48 : 40);
    const detailed = near && !crowded && !this.simplifyFor;
    if (detailed === this.detailed) return;
    this.detailed = detailed;
    for (const actor of this.actors.values()) this.setActorModel(actor, detailed);
  }
  updateHelicopter(landed) {
    if (landed || this.helicopterProgress > 0) this.redrawSide = true;
    this.helicopterProgress = landed ? Math.min(1, this.helicopterProgress + 0.16) : Math.max(0, this.helicopterProgress - 0.12);
    const altitude = 1 - this.helicopterProgress;
    this.chopper.visible = Boolean(this.overviewHelipad) && this.helicopterProgress > 0;
    if (this.roofHelicopter) {
      this.roofHelicopter.visible = this.chopper.visible;
      this.roofHelicopter.position.y = this.roofHelicopter.scale.y * 0.115 + altitude * 12;
    }
    if (this.chopper.visible) {
      this.chopper.position.copy(this.overviewHelipad.center);
      this.chopper.position.x += altitude * 2;
      this.chopper.position.y += this.chopper.scale.y * 0.115 + altitude * 1.8;
    }
  }
  draw(alpha, delta, dt = 0) {
    this.controls.update();
    if (!delta && !this.redraw && !(this.sideVisible && this.redrawSide)) return;
    this.redraw = false;
    this.updateActorDetail(dt);
    animationTime.value += delta;
    for (const a of this.actors.values()) {
      a.root.position.lerpVectors(a.start, a.dest, alpha);
      a.mixer.update(delta);
    }
    if (this.roofHelicopter?.visible) this.roofHelicopter.userData.rotor.rotation.y += delta * 22;
    if (this.chopper?.visible) this.chopper.userData.rotor.rotation.y += delta * 22;
    this.main.renderer.render(this.main.scene, this.main.camera);
    if (this.sideVisible && (this.redrawSide || this.chopper.visible)) {
      this.side.renderer.render(this.side.scene, this.side.camera);
      this.redrawSide = false;
    }
  }
}
