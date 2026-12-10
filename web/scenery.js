import * as T from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';
import { clone } from 'three/addons/utils/SkeletonUtils.js';

const cube = new T.BoxGeometry(),
  ball = new T.IcosahedronGeometry(1, 0);
const tube = new T.CylinderGeometry(1, 0.8, 1, 10);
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
    const mat = material(color, alpha),
      key = shape.uuid + mat.uuid;
    if (!this.items.has(key)) this.items.set(key, { shape, mat, matrices: [] });
    const o = new T.Object3D();
    o.position.set(x, y, z);
    o.scale.set(w, h, d);
    o.rotation.set(pitch, angle, 0, 'YXZ');
    o.updateMatrix();
    this.items.get(key).matrices.push(o.matrix);
  }
  finish() {
    const group = new T.Group();
    for (const { shape, mat, matrices } of this.items.values()) {
      const mesh = new T.InstancedMesh(shape, mat, matrices.length);
      matrices.forEach((v, i) => mesh.setMatrixAt(i, v));
      mesh.castShadow = true;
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
function canvasView(host, shadows) {
  const renderer = new T.WebGLRenderer({ alpha: true, antialias: true, powerPreference: 'high-performance' });
  renderer.setPixelRatio(Math.min(window.devicePixelRatio, 1.7));
  renderer.shadowMap.enabled = shadows;
  renderer.shadowMap.type = T.PCFSoftShadowMap;
  renderer.toneMapping = T.ACESFilmicToneMapping;
  renderer.toneMappingExposure = 1.16;
  host.append(renderer.domElement);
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
function fit(v, height) {
  const { clientWidth: w, clientHeight: h } = v.host;
  if (!h || !w) return;
  const aspect = w / h;
  v.camera.left = (-height * aspect) / 2;
  v.camera.right = -v.camera.left;
  v.camera.top = height / 2;
  v.camera.bottom = -height / 2;
  v.camera.updateProjectionMatrix();
  v.renderer.setSize(w, h, false);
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
function tower(b, floor, mini = false) {
  const vertices = [],
    colors = [];
  const bays = mini ? 10 : 28,
    strips = 4;
  const height = mini ? 1.35 : b.floorHeight;
  const halfX = mini ? 2.65 : b.width / 2,
    halfZ = mini ? 1.95 : b.height / 2;
  function corner(index, t, offset = 0) {
    const side = Math.floor(index / bays) % 4,
      u = (2 * (index % bays)) / bays - 1;
    // Скругление углов плавно соединяет плоские участки витражей.
    const exponent = mini ? 5 : 28;
    const radius = 1 / Math.pow(1 + Math.pow(Math.abs(u), exponent), 1 / exponent);
    const x = [1, -u, -1, u][side] * (halfX + offset) * radius;
    const z = [u, 1, -u, -1][side] * (halfZ + offset) * radius;
    const angle = (floor + t) * (mini ? overviewTwist : twist);
    return new T.Vector3(
      x * Math.cos(angle) + z * Math.sin(angle),
      (floor + t) * height - (mini ? 0 : 0.41),
      z * Math.cos(angle) - x * Math.sin(angle),
    );
  }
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
  const edgeX = b.map === 2 ? 65 : b.width / 2 + 16;
  const edgeZ = b.map === 2 ? 65 : b.height / 2 + 16;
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
        if (b.map === 2) {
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
// Песчаная поверхность стоит на фиксированной отметке. В разрезе открываем
// грунт от кромки выбранного уровня до поверхности, сохраняя все его слои.
function desert(b) {
  const group = new T.Group(),
    p = new Parts();
  const x = b.width / 2,
    z = b.height / 2,
    margin = 18;
  const vertices = [],
    colors = [];
  const layers = ['#704034', '#8a4b37', '#b36b47', '#9e583c', '#c17b50', '#e1a466', '#d99c60'];
  const subdivisions = 32;
  function point(i, j) {
    const t = j / layers.length,
      side = Math.floor(i / subdivisions) % 4;
    const u = (2 * (i % subdivisions)) / subdivisions - 1;
    const a = (i * 2 * Math.PI) / (4 * subdivisions);
    const wave = Math.sin(t * Math.PI) * (0.036 * Math.sin(9 * a + j * 0.4) + 0.019 * Math.cos(23 * a));
    return [[1, -u, -1, u][side] * (x + t * margin), t + wave, [u, 1, -u, -1][side] * (z + t * margin)];
  }
  for (let j = 0; j < layers.length; ++j)
    for (let i = 0; i < 4 * subdivisions; ++i) {
      const a = point(i, j),
        r = point(i + 1, j),
        c = point(i + 1, j + 1),
        l = point(i, j + 1);
      const color = new T.Color(layers[j]).multiplyScalar(0.94 + 0.09 * Math.sin(i * 73 + j));
      for (const v of [a, l, r, r, l, c]) {
        vertices.push(...v);
        colors.push(color.r, color.g, color.b);
      }
    }
  const cut = coloredMesh(vertices, colors);
  group.add(cut);
  const w = x + margin,
    d = z + margin;
  for (const side of [-1, 1]) {
    p.part(side * (w + 100), -0.5, 0, 200, 1, 2 * d, '#d6a36a');
    p.part(0, -0.5, side * (d + 100), 2 * w + 400, 1, 200, '#d6a36a');
  }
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
  // Входной тамбур, вентиляционные оголовки и сигнальная мачта на поверхности.
  p.part(-w - 7, 2.05, 0, 9, 4.1, 8, '#848475');
  p.part(-w - 7, 4.2, 0, 10.2, 0.5, 9, '#a4a296');
  p.part(-w - 11.55, 1.8, 0, 0.18, 3.6, 4.4, '#374346');
  p.part(-w - 11.7, 3.55, 0, 0.24, 0.34, 2.5, '#efc46f');
  p.part(-w - 4, 6.1, 2, 0.18, 12.2, 0.18, '#635951');
  p.part(-w - 4, 12.4, 2, 0.32, 0.4, 0.32, '#dc5436', ball);
  for (const u of [-9, 5, 10]) {
    p.part(u, 1.5, -d - 6, 3.4, 3, 3.4, '#6c7771');
    for (let j = 0; j < 4; ++j) p.part(u, 1.1 + j * 0.48, -d - 4.27, 3, 0.18, 0.1, '#2d3838');
    p.part(u, 3.2, -d - 6, 4, 0.41, 4, '#949883');
  }
  const surface = p.finish();
  surface.position.y = b.floors * b.floorHeight + 2;
  group.add(surface);
  group.userData.cut = cut;
  group.userData.surface = surface;
  return group;
}

function overview(b) {
  const group = new T.Group(),
    base = new Parts();
  group.userData.levels = [];
  for (let f = 0; f < b.floors; ++f) {
    let level;
    if (b.map === 2) level = tower(b, f, true);
    else {
      const p = new Parts();
      p.part(0, 0.68, 0, 7.6, 1.23, 4.7, b.map ? '#656963' : '#99b3ae');
      p.part(0, 0.05, 0, 7.74, 0.12, 4.84, '#afb2ad');
      if (b.map === 1) {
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
      level.position.y = f * 1.35;
      level.traverse((o) => {
        if (!o.isMesh) return;
        o.material = o.material.clone();
        o.userData.ownMaterial = true;
      });
    }
    group.userData.levels.push(level);
    group.add(level);
  }
  if (b.map === 1) {
    const top = b.floors * 1.35;
    base.part(0, -0.23, 0, 9.8, 0.46, 5.15, '#774d3b');
    base.part(0, top + 0.25, 0, 9.86, 0.53, 5.26, '#d09a62');
    base.part(-1.5, top + 0.92, 0, 2, 0.85, 1.65, '#86887c');
    base.part(-1.5, top + 1.38, 0, 2.2, 0.15, 1.8, '#aeab98');
    for (const u of [1, 1.75]) base.part(u, top + 0.95, 0, 0.48, 0.9, 0.56, '#777c77');
  } else base.part(0, -0.23, 0, 8.5, 0.45, 7, '#515c65');
  if (b.map === 2) {
    const top = b.floors * 1.35;
    base.part(0, top - 0.01, 0, 2.7, 0.1, 2.7, '#666959', tube);
    for (const x of [-0.47, 0.47]) base.part(x, top + 0.06, 0, 0.19, 0.04, 1.37, '#e8d480');
    base.part(0, top + 0.06, 0, 0.95, 0.04, 0.18, '#e8d480');
  }
  group.add(base.finish());
  return group;
}

// Самостоятельный пояс фасада между двумя плитами. За стеклом нижних
// этажей достаточно простенков и перекрытий, мебель видна только в разрезе.
function facade(b, floor) {
  const parts = new Parts(),
    H = b.floorHeight;
  const trim = ['#c0d1cc', '#929789', '#8fabc0'][b.map];
  const wall = ['#769896', '#525f5e', '#304d68'][b.map];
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
        const h = [2.75, 1.35, 3.92][b.map];
        panel(x, 2.45, 0.01, span - 0.22, h, 0.1, glass);
        panel(x - span / 2, 2.28, 0.07, 0.13, H - 0.43, 0.16, trim);
        if (b.map === 2) panel(x, 3.27, 0.08, span, 0.09, 0.08, trim);
      }
      if (!floor && !alongX && (side < 0 || b.map === 0)) {
        panel(cz, 1.82, 0.2, 5.8, 3.64, 0.4, '#263f4e');
        panel(cz, 3.75, 0.8, 7.5, 0.3, 2.5, trim);
        for (const x of [-2.5, 0, 2.5]) panel(cz + x, 1.82, 0.45, 0.13, 3.64, 0.15, trim);
      }
    }
  return parts.finish();
}
function furnishing(p, t, x, z, pair) {
  if (t === 3 || t === 4) {
    const w = pair ? 1.85 : 0.9;
    x += pair ? 0.5 : 0;
    for (let side of [-1, 1]) p.part(x + side * (w / 2 - 0.13), 0.35, z, 0.12, 0.7, 0.68, '#54585a');
    p.part(x, 0.78, z, w, 0.16, 0.9, t === 3 ? '#ac8663' : '#b0c9c4');
    if (t === 3) {
      p.part(x, 0.99, z - 0.17, 0.13, 0.34, 0.12, '#434951');
      p.part(x, 1.22, z - 0.19, 0.76, 0.45, 0.09, '#273b48');
      p.part(x, 1.23, z - 0.135, 0.65, 0.32, 0.02, '#71919a');
      p.part(x, 0.89, z + 0.17, 0.45, 0.035, 0.15, '#525e63');
      p.part(x + 0.37, 0.36, z + 0.43, 0.48, 0.12, 0.43, '#505d63');
      p.part(x + 0.37, 0.59, z + 0.64, 0.5, 0.5, 0.1, '#677478');
    } else {
      p.part(x, 0.94, z, w, 0.21, 0.85, '#d8e2d9');
      p.part(x - w * 0.27, 1.09, z, w * 0.32, 0.12, 0.73, '#f3eadc');
      p.part(x + w * 0.16, 1.07, z, w * 0.55, 0.08, 0.82, '#73abae');
    }
  } else if (t === 5) {
    p.part(x, 0.53, z, 0.9, 1.02, 0.92, '#939281');
    p.part(x, 0.62, z, 0.95, 0.08, 0.96, '#696f68');
  } else if (t === 6) {
    p.part(x, 0.28, z, 0.57, 0.55, 0.57, '#b0876b', tube);
    p.part(x, 0.8, z, 0.105, 1, 0.1, '#6b6346');
    for (let j = 0; j < 5; j++)
      p.part(
        x + Math.cos(j * 2.4) * 0.23,
        1.03 + j * 0.12,
        z + Math.sin(j * 2.4) * 0.23,
        0.38,
        0.48,
        0.34,
        j % 2 ? '#50795a' : '#6d8957',
        ball,
      );
  }
}
// Один и тот же разрез показывает исходящий марш и марш в проёме нижней плиты.
function staircase(p, b, well, base) {
  const [x, entry, dir] = well,
    run = b.stairRun,
    steps = b.risers / 2,
    half = b.floorHeight / 2;
  const z = (depth) => entry + dir * depth;
  const tread = b.map === 1 ? '#838e87' : '#bab5a7',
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
  const [x, entry, dir] = well,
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
  if (f > 0) staircase(p, b, well, -b.floorHeight);
  if (f < b.floors - 1) staircase(p, b, well, 0);
  // На крайних этажах одна из дорожек заканчивается, проём закрыт перилами.
  if (f === 0 || f === b.floors - 1) {
    const lane = f === 0 ? 1 : -1;
    p.part(x + lane, 1.48, z(0.5), 2, 0.09, 0.09, metal);
    for (const offset of [-0.96, 0.96]) p.part(x + lane + offset, 0.75, z(0.5), 0.09, 1.5, 0.09, metal);
  }
}
function floorModel(b, f) {
  const p = new Parts(),
    w = b.width,
    h = b.height,
    base = f * w * h;
  for (const well of b.wells) stairOpening(p, b, well, f);
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++) {
      let idx = base + y * w + x,
        t = b.tiles[idx],
        outer = x === 0 || y === 0 || x === w - 1 || y === h - 1;
      if (t === 15 || t === 16) continue;
      const corridor = Math.abs(y - Math.floor(h / 2)) < 3;
      const floorColors =
        b.map === 1
          ? ['#79827c', '#828984']
          : corridor
            ? ['#bcb8b2', '#c6c0b9']
            : x < w / 3
              ? ['#bca48c', '#c3ab93']
              : ['#bfb7ae', '#c8bfb4'];
      const tileColor = t === 9 ? '#90b688' : t === 10 ? '#c6af71' : floorColors[(x + y) % 2];
      p.part(x, -0.21, y, 0.995, 0.42, 0.995, tileColor);
      if (t === 1 || t === 2) {
        let front = x === w - 1 || y === h - 1,
          height = outer ? (front ? 0.85 : 2.1) : 1.9;
        let wallColor = b.map === 1 ? '#777e79' : outer ? '#b8bdbe' : '#c6bdb2';
        if (t === 2) {
          p.part(x, height / 2, y, 1, height, 1, '#8aaaba', cube, 0.28);
          p.part(x, height, y, 1, 0.11, 1, '#72828c');
          p.part(x, height / 2, y, 0.1, height, 0.1, '#6a7b86');
        } else {
          p.part(x, height / 2, y, 1, height, 1, wallColor);
          p.part(x, height + 0.025, y, 1.005, 0.06, 1.005, '#e1d8c8');
          p.part(x, 0.15, y, 1.02, 0.23, 1.02, '#8f8980');
        }
      } else if (t >= 3 && t <= 6) {
        if ((t === 3 || t === 4) && x > 0 && b.tiles[idx - 1] === t) continue;
        furnishing(p, t, x, y, b.tiles[idx + 1] === t);
      } else if (t === 12) {
        p.part(x, 0.36, y, 0.99, 0.63, 0.87, '#a38267');
        p.part(x, 0.82, y - 0.33, 0.99, 0.63, 0.23, '#b19175');
      } else if (t === 13) {
        p.part(x, 0.45, y, 0.23, 0.9, 0.42, '#625f5a');
        p.part(x, 0.93, y, 1, 0.16, 1.3, '#9b795a');
        for (const side of [-1, 1]) {
          p.part(x, 0.43, y + side * 0.49, 0.57, 0.13, 0.43, '#6e7770');
          p.part(x, 0.68, y + side * 0.66, 0.57, 0.5, 0.1, '#76817b');
        }
      } else if (t === 14) {
        p.part(x, 1, y, 1, 2, 1, '#797c7c');
        for (const side of [-1, 1]) p.part(x + side * 0.18, 0.94, y + 0.51, 0.34, 1.7, 0.035, '#aaaead');
        p.part(x, 1.94, y + 0.52, 0.35, 0.1, 0.04, '#c7ebac');
      } else if (t === 8) {
        for (const offset of [-0.25, 0, 0.25]) p.part(x + offset, 0.02, y, 0.09, 0.04, 0.86, '#e1bd6e');
      } else if (t === 9 || t === 11) {
        p.part(x, 1.32, y - 0.36, 0.09, 2.64, 0.09, '#666d61');
        p.part(x, 2.4, y - 0.36, 1.08, 0.52, 0.13, '#228650');
        p.part(x, 2.4, y - 0.28, 0.57, 0.08, 0.03, '#e8f5d6');
        p.part(x - 0.18, 2.47, y - 0.28, 0.085, 0.19, 0.03, '#e8f5d6');
      } else if (t === 7) {
        for (let s of [-1, 1]) p.part(x + s * 0.46, 0.9, y, 0.06, 1.8, 0.22, '#977e64');
        p.part(x, 1.78, y, 1, 0.13, 0.22, '#aa8c70');
      }
    }
  return p.finish();
}
const signFace = new T.PlaneGeometry(1.02, 0.3);
const signMaterials = new Map();
const unlitSign = new T.MeshBasicMaterial({ color: '#283134' });

function illuminatedSign(text) {
  if (signMaterials.has(text)) return signMaterials.get(text);
  const canvas = document.createElement('canvas');
  canvas.width = 256;
  canvas.height = 76;
  const ctx = canvas.getContext('2d');
  ctx.fillStyle = '#075440';
  ctx.fillRect(0, 0, canvas.width, canvas.height);
  ctx.strokeStyle = '#e0f9ee';
  ctx.lineWidth = 3;
  ctx.strokeRect(5, 5, 246, 66);
  ctx.fillStyle = '#f1fff8';
  ctx.font = 'bold 34px system-ui, sans-serif';
  ctx.textAlign = 'center';
  ctx.textBaseline = 'middle';
  ctx.fillText(text, 128, 40);
  const texture = new T.CanvasTexture(canvas);
  texture.colorSpace = T.SRGBColorSpace;
  const mat = new T.MeshBasicMaterial({ map: texture, toneMapped: false });
  signMaterials.set(text, mat);
  return mat;
}

function buildSigns(layout, floor, deck) {
  const signs = new Map();
  const area = layout.width * layout.height;
  const brackets = new Parts();
  for (const [index, direction] of layout.signs) {
    if (Math.floor(index / area) !== floor) continue;
    const x = index % layout.width, z = Math.floor((index % area) / layout.width);
    const y = 2.45;
    brackets.part(x, y, z, 1.08, 0.34, 0.13, '#243137');
    for (const offset of [-0.36, 0.36])
      brackets.part(x + offset, y + 0.25, z, 0.045, 0.2, 0.045, '#3e474b');
    const faces = [0, 1].map((side) => {
      const arrow = (side === 0 ? ['→', '↓', '←', '↑'] : ['←', '↑', '→', '↓'])[direction];
      const board = illuminatedSign(arrow ? 'ВЫХОД ' + arrow : layout.tiles[index] === 10 ? 'ПЛОЩАДКА' : 'ВЫХОД');
      const face = new T.Mesh(signFace, board);
      face.position.set(x, y, z + (side === 0 ? 0.071 : -0.071));
      face.rotation.y = side * Math.PI;
      deck.add(face);
      return { face, board };
    });
    signs.set(index, faces);
  }
  deck.add(brackets.finish());
  return signs;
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
    this.models = [];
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
    this.observer.observe(this.side.host);
  }
  async load() {
    const manifest = await (await fetch('./characters/manifest.json')).json(),
      loader = new GLTFLoader();
    this.models = await Promise.all(
      manifest.map(async (m) => {
        const g = await loader.loadAsync('./characters/' + m.file);
        const bounds = new T.Box3().setFromObject(g.scene);
        return { scene: g.scene, clips: g.animations, scale: 2.25 / (bounds.max.y - bounds.min.y) };
      }),
    );
  }
  reset(b) {
    this.b = b;
    this.helicopterProgress = 0;
    this.clearActors();
    this.clearOverlay();
    for (const group of [this.stack, this.district, this.buildingModel, this.chopper])
      if (group) disposeGroup(group);
    this.stack = new T.Group();
    this.main.scene.add(this.stack);
    const underground = b.map === 1;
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
    this.buildingModel = overview(b);
    this.chopper = helicopter();
    this.chopper.visible = false;
    this.side.scene.add(this.district, this.buildingModel, this.chopper);
    this.side.scene.fog = new T.Fog('#354052', 19, 43);

    this.exterior = new T.Group();
    this.exterior.position.set((b.width - 1) / 2, 0, (b.height - 1) / 2);
    this.stack.add(this.exterior);
    const plinth = new Parts();
    plinth.part(0, -0.86, 0, b.width + 3, 0.9, b.height + 3, '#838c92');
    this.exterior.add(plinth.finish());
    const area = b.width * b.height;
    this.roofHelicopter = null;
    this.levels = Array.from({ length: b.floors }, (_, f) => {
      const deck = floorModel(b, f),
        shell = b.map === 2 ? tower(b, f) : underground ? new T.Group() : facade(b, f);
      deck.position.y = f * b.floorHeight;
      this.stack.add(deck);
      if (b.map === 2) this.exterior.add(shell);
      else {
        shell.position.y = deck.position.y;
        this.stack.add(shell);
      }
      const pads = b.tiles.slice(f * area, (f + 1) * area).flatMap((t, i) => (t === 10 ? [i] : []));
      if (pads.length) {
        const heli = (this.roofHelicopter = helicopter());
        heli.scale.setScalar(1.65);
        heli.position.x = pads.reduce((sum, i) => sum + (i % b.width), 0) / pads.length;
        heli.position.z = pads.reduce((sum, i) => sum + Math.floor(i / b.width), 0) / pads.length;
        const paint = new Parts(),
          { x, z } = heli.position;
        for (const side of [-1, 1]) paint.part(x + side * 0.54, 0.06, z, 0.27, 0.04, 2.2, '#fff1b4');
        paint.part(x, 0.06, z, 1.1, 0.04, 0.25, '#fff1b4');
        deck.add(heli, paint.finish());
      }
      return { deck, shell, signs: buildSigns(b, f, deck) };
    });
    this.side.camera.position.set(13, b.floors * 0.7 + 6, 18);
    this.side.camera.lookAt(0, b.floors * 0.63, 0);
    this.resize();
  }
  selectFloor(level) {
    this.floor = level;
    this.redraw = this.redrawSide = true;
    this.wellFocus = 0;
    this.stack.position.y = -level * this.b.floorHeight;
    if (this.terrain) {
      const { cut, surface } = this.terrain;
      cut.position.y = level * this.b.floorHeight - 0.38;
      cut.scale.y = surface.position.y - cut.position.y;
    }
    // Приводим оболочку к локальным осям выбранной плиты. Координаты
    // лестниц, маршрутов и агентов остаются в системе отсчёта этажа.
    this.exterior.rotation.y = this.b.map === 2 ? -level * twist : 0;
    this.levels.forEach(({ deck, shell }, f) => {
      deck.visible = f === level;
      shell.visible = f < level;
      this.buildingModel.userData.levels[f].traverse((o) => {
        if (o.isMesh) o.material.emissive.set(f === level ? '#7350cf' : '#000000');
      });
    });
    this.clearOverlay();
    this.graph = this.levels[level].graph;
    this.frameBuilding();
  }
  frameBuilding() {
    const cx = (this.b.width - 1) / 2,
      cz = (this.b.height - 1) / 2;
    this.controls.target.set(cx - 6, -this.floor * this.b.floorHeight * 0.43, cz - 2.6);
    if (this.terrain) this.controls.target.y = this.terrain.cut.scale.y * 0.52;
    this.main.camera.position
      .copy(this.controls.target)
      .add(this.terrain ? new T.Vector3(-63, 233, 140) : new T.Vector3(-67, 121, 155));
    this.main.camera.zoom = 1;
    this.controls.update();
    this.resize();
  }
  graphLayer() {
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
    const graph = lines(data, 0x385ac2, 0.57);
    this.levels[this.floor].deck.add(graph);
    this.levels[this.floor].graph = graph;
    return graph;
  }
  cellIndex([x, z, f]) {
    return (f * this.b.height + z) * this.b.width + x;
  }
  surface(pt) {
    return (pt[2] - this.floor + this.b.rises[this.cellIndex(pt)] / this.b.risers) * this.b.floorHeight;
  }
  onCut(pt) {
    return pt[2] === this.floor || (pt[2] === this.floor - 1 && this.b.tiles[this.cellIndex(pt)] === 16);
  }
  visibleEdge(a, b) {
    return (this.onCut(a) && this.onCut(b)) || (a[2] !== b[2] && Math.min(a[2], b[2]) === this.floor);
  }
  focusStair() {
    const [x, y, dir] = this.b.wells[this.wellFocus++ % this.b.wells.length];
    const center = new T.Vector3(x, 1.7, y + (dir * (this.b.stairRun + 1)) / 2);
    this.main.camera.position.copy(center).add(new T.Vector3(-15, 19, -dir * 24));
    this.controls.target.copy(center);
    this.main.camera.zoom = Math.min(this.controls.maxZoom, this.main.camera.top / 6.7);
    this.main.camera.updateProjectionMatrix();
    this.controls.update();
  }
  resize() {
    if (!this.b) return;
    this.redraw = this.redrawSide = true;
    const aspect = this.main.host.clientWidth / Math.max(1, this.main.host.clientHeight);
    const width = this.b.width * 0.93 + this.b.height * 0.38;
    const fullHeight =
      this.b.height * 0.56 + this.b.width * 0.24 + (this.floor || 0) * this.b.floorHeight * 0.83 + 5;
    const height = this.terrain ? 99 + this.terrain.cut.scale.y * 0.35 : fullHeight;
    fit(this.main, Math.max(height, (width * 1.1) / aspect) * 1.13);
    const sideAspect = this.side.host.clientWidth / Math.max(1, this.side.host.clientHeight);
    fit(this.side, Math.max(this.b.floors * 1.35 + 4.3, 9.4 / sideAspect) * 1.13);
  }
  releaseActor(a) {
    a.mixer?.stopAllAction();
    a.mixer?.uncacheRoot(a.root);
    a.root.removeFromParent();
    a.root.traverse((n) => {
      if (n.isSkinnedMesh) n.skeleton.dispose();
    });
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
    if (flags.path) {
      this.drawTrail(detail.route, 0x985af1, 0.47);
      for (const at of detail.route)
        if (this.onCut(at)) parts.part(at[0], this.surface(at) + 0.32, at[1], 0.28, 0.22, 0.28, '#9863dc', ball);
    }
    if (flags.history) this.drawTrail(detail.history, 0x4cdac6, 0.25);
    if (!flags.search) return;
    for (const [i, at] of detail.search.entries()) {
      const size = i < 32 ? 0.54 : 0.32;
      parts.part(at[0], this.surface(at) + 0.16, at[1], size, 0.06, size, '#baa0fa', cube, 0.66);
    }
    const target = detail.searchTarget;
    if (target && this.onCut(target))
      parts.part(target[0], this.surface(target) + 0.52, target[1], 0.56, 0.56, 0.56, '#ffd083', ball);
  }
  addHazardLayers(parts, snapshot) {
    const signs = this.levels[this.floor].signs;
    for (const faces of signs.values())
      for (const { face, board } of faces) face.material = board;
    for (const [x, z, floor, type, smoke, signOff] of snapshot.hazards) {
      if (floor !== this.floor) continue;
      const at = [x, z, floor], y = this.surface(at);
      if (signOff)
        for (const { face } of signs.get(this.cellIndex(at)) || []) face.material = unlitSign;
      if (type === 1) parts.part(x, y + 0.8, z, 1, 1.6, 0.42, '#ba6149');
      if (type === 2) parts.part(x, y + 0.89, z, 0.65, 1.55, 0.65, '#f78835', ball);
      if (type === 4) parts.part(x, y + 0.38, z, 0.83, 0.76, 0.83, '#9a6249');
      if (type === 5) parts.part(x, y + 0.07, z, 0.94, 0.1, 0.94, '#d65562', cube, 0.52);
      if (smoke)
        parts.part(x + 0.13, y + 1.1 + smoke * 0.24, z, 0.38 + smoke * 0.21, 0.55 + smoke * 0.22,
          0.44 + smoke * 0.2, '#69747d', ball, [0.2, 0.35, 0.55][smoke - 1]);
    }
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
    if (flags.graph && !this.graph) this.graph = this.graphLayer();
    if (this.graph) this.graph.visible = flags.graph;
    this.main.renderer.toneMappingExposure = snapshot.dark[this.floor] ? 0.34 : 1.16;
    const parts = new Parts();
    this.addHazardLayers(parts, snapshot);
    if (detail) this.addAgentLayers(parts, detail, flags);
    if (flags.density) this.addDensity(parts, snapshot);
    if (telemetry) this.addTelemetry(parts, flags, telemetry);
    this.highlight.add(parts.finish());
  }
  createActor(id, model, detailed, x, z) {
    const source = this.models[model],
      root = detailed ? clone(source.scene) : new T.Group();
    root.userData.agent = id;
    const mixer = detailed ? new T.AnimationMixer(root) : null;
    const actor = { root, mixer, detailed, actions: {}, dest: new T.Vector3(), start: new T.Vector3() };
    if (detailed) {
      root.scale.setScalar(source.scale);
      root.traverse((o) => {
        if (o.isMesh) o.castShadow = true;
      });
      for (const clip of source.clips) actor.actions[clip.name] = mixer.clipAction(clip);
    } else {
      const body = new T.Mesh(tube, material(['#5f7596', '#7b6e89', '#88a1a0', '#849493'][model % 4]));
      body.position.y = 0.79;
      body.scale.set(0.32, 1.45, 0.29);
      const head = new T.Mesh(ball, material('#b59579'));
      head.position.y = 1.72;
      head.scale.setScalar(0.32);
      root.add(body, head);
    }
    this.actors.set(id, actor);
    this.main.scene.add(root);
    root.position.set(x, 0, z);
    return actor;
  }
  animateActor(actor, state, moving, speed, alarm) {
    if (!actor.mixer) return;
    const name =
      state === 5 ? 'RecieveHit' : moving ? (alarm ? 'Run' : 'Walk') : state === 1 ? 'SitDown' : 'Idle';
    if (actor.name !== name) {
      actor.actions[actor.name]?.fadeOut(0.12);
      const action = actor.actions[name];
      action.reset().fadeIn(0.12).play();
      if (name === 'SitDown') {
        action.setLoop(T.LoopOnce, 1);
        action.clampWhenFinished = true;
      }
      actor.name = name;
    }
    actor.mixer.timeScale = moving ? speed / 125 : 1;
  }
  updateActors(snapshot, teleport = false) {
    const visible = new Set();
    for (const [id, x, z, elevation, heading, state, model, speed, moving, lowerFloor, upperFloor] of snapshot.people) {
      if (this.floor !== lowerFloor && this.floor !== upperFloor) continue;
      visible.add(id);
      const center = this.controls.target;
      const detailed =
        snapshot.total <= 200 || (this.main.camera.zoom > 1.3 && Math.hypot(x - center.x, z - center.z) < 8);
      let actor = this.actors.get(id);
      if (actor && actor.detailed !== detailed) {
        this.releaseActor(actor);
        actor = null;
      }
      actor ??= this.createActor(id, model, detailed, x, z);
      actor.start.copy(actor.root.position);
      actor.dest.set(x, (elevation - this.floor) * this.b.floorHeight, z);
      if (teleport) actor.start.copy(actor.dest);
      actor.root.rotation.y = [Math.PI / 2, 0, -Math.PI / 2, Math.PI][heading];
      this.animateActor(actor, state, moving, speed, snapshot.alarm);
    }
    for (const [id, a] of this.actors)
      if (!visible.has(id)) {
        this.releaseActor(a);
        this.actors.delete(id);
      }
    this.updateHelicopter(snapshot.helicopter);
  }
  updateHelicopter(landed) {
    if (landed || this.helicopterProgress > 0) this.redrawSide = true;
    this.helicopterProgress = landed ? Math.min(1, this.helicopterProgress + 0.16) : Math.max(0, this.helicopterProgress - 0.12);
    this.chopper.visible = this.b.map === 2 && this.helicopterProgress > 0;
    if (this.roofHelicopter) {
      this.roofHelicopter.visible = this.chopper.visible;
      this.roofHelicopter.position.y = 0.28 + (1 - this.helicopterProgress) * 7;
    }
    this.chopper.position.set(
      (1 - this.helicopterProgress) * 4,
      this.b.floors * 1.35 + 0.24 + (1 - this.helicopterProgress) * 1.8,
      0,
    );
  }
  draw(alpha, delta) {
    this.controls.update();
    if (!delta && !this.redraw && !this.redrawSide) return;
    this.redraw = false;
    for (const a of this.actors.values()) {
      a.root.position.lerpVectors(a.start, a.dest, alpha);
      a.mixer?.update(delta);
    }
    if (this.roofHelicopter?.visible) this.roofHelicopter.userData.rotor.rotation.y += delta * 22;
    if (this.chopper?.visible) this.chopper.userData.rotor.rotation.y += delta * 22;
    this.main.renderer.render(this.main.scene, this.main.camera);
    if (this.redrawSide || this.chopper.visible) {
      this.side.renderer.render(this.side.scene, this.side.camera);
      this.redrawSide = false;
    }
  }
}
