/* Kinetik · gerçek kol parçalarıyla 3D ön izleme
   Parçalar assets/3DTasarim klasöründeki STL dosyalarından gelir (assets/arm-model-data.js).
   STL'ler montaj koordinatındadır: birim mm, Y yukarı, ağız +Z yönüne bakar, kol dik durur.

   RIG: her eklemin hangi parçaları taşıdığı, pivot noktası (mm), dönme ekseni ve yönü.
   - ref: STL'deki duruşa karşılık gelen servo açısı.
   - sign: gerçek kolda eklem ters dönüyorsa 1 ↔ -1 yap. */
(function () {
  'use strict';
  const DEG = Math.PI / 180;

  const COLORS = {
    'Fixed base': 'red',
    'Support Leg_1': 'black', 'Support Leg_2': 'black', 'Support Leg_3': 'black', 'Support Leg_4': 'black', 'Support Leg_5': 'black',
    'Rotating base': 'white', 'Rotating base central cover': 'black',
    'Rotating base adapter for servo1': 'black', 'Rotating base adapter for servo2': 'black',
    'Forearm rotation joint_1': 'black', 'Forearm rotation joint_2': 'black',
    'Forearm for servo': 'white', 'Forearm part for shaft': 'black',
    'Forearm–Arm joint_3': 'black', 'Forearm–Arm joint_4': 'black', 'Forearm–Arm joint_5': 'black',
    'Forearm–Arm joint_1': 'red', 'Forearm–Arm joint_2': 'red',
    'Arm part for servos': 'white', 'Arm part for shafts': 'white',
    'Gripper joint (servo)': 'black', 'Gripper joint (shaft)': 'black', 'Gripper joint connector': 'carbon',
    'Servo mount for gripper rotation': 'white', 'Gripper cover': 'black',
    'Rotary Body of the Gripper': 'black', 'Gripper servo housing (rotary part)': 'red', 'Gripper shaft support': 'red',
    'Gripper rack and shaft housing': 'black', 'Rack gear housing': 'black', 'Gripper gear': 'white',
    'Rack gear_1': 'white', 'Rack gear_2': 'white', 'Gripper finger_1': 'white', 'Gripper finger_2': 'white'
  };

  // Zincir sırası önemli: her eklem bir öncekinin içinde döner.
  const RIG = [
    { id: 'base', axisId: 6, parts: ['Fixed base', 'Support Leg_1', 'Support Leg_2', 'Support Leg_3', 'Support Leg_4', 'Support Leg_5'] },
    { id: 'yaw', axisId: 6, joint: 6, axis: 'y', pivot: [0, 0, 0], ref: 82, sign: 1,
      parts: ['Rotating base', 'Rotating base central cover', 'Rotating base adapter for servo1', 'Rotating base adapter for servo2'] },
    { id: 'shoulder', axisId: 7, joint: 7, axis: 'x', pivot: [0, 121.6, 20], ref: 90, sign: 1,
      parts: ['Forearm rotation joint_1', 'Forearm rotation joint_2', 'Forearm for servo', 'Forearm part for shaft'] },
    { id: 'elbow', axisId: 4, joint: 4, axis: 'x', pivot: [0, 238.4, 20], ref: 90, sign: -1,
      parts: ['Forearm–Arm joint_3', 'Forearm–Arm joint_4', 'Forearm–Arm joint_5'] },
    { id: 'side', axisId: 5, joint: 5, axis: 'z', pivot: [0, 300.9, 20], ref: 97, sign: 1,
      parts: ['Forearm–Arm joint_1', 'Forearm–Arm joint_2', 'Arm part for servos', 'Arm part for shafts'] },
    { id: 'head', axisId: 3, joint: 3, axis: 'x', pivot: [0, 377.9, 20], ref: 90, sign: 1,
      parts: ['Gripper joint (servo)', 'Gripper joint (shaft)', 'Gripper joint connector', 'Servo mount for gripper rotation', 'Gripper cover'] },
    { id: 'roll', axisId: 2, joint: 2, axis: 'z', pivot: [0, 453.8, 0], ref: 105, sign: 1,
      parts: ['Rotary Body of the Gripper', 'Gripper servo housing (rotary part)', 'Gripper shaft support', 'Gripper rack and shaft housing', 'Rack gear housing', 'Gripper gear'] },
    { id: 'fingerA', axisId: 1, parent: 'roll', slide: 'x', dir: 1, parts: ['Rack gear_1', 'Gripper finger_1'] },
    { id: 'fingerB', axisId: 1, parent: 'roll', slide: 'x', dir: -1, parts: ['Rack gear_2', 'Gripper finger_2'] }
  ];
  // Ağız (A1): 0° = tam açık, 180° = parmaklar birleşik. Değerler STL konumuna göre mm kayma.
  // STL'de parmak uçları arası 22,6 mm; her parmak 11,3 mm içe kayınca kapanır.
  // Gerçek kolda ağız ters çalışıyorsa open ve close değerlerini yer değiştir.
  const GRIP = { open: -8, close: 11.2 };

  function decode(b64, Type) {
    const s = atob(b64), u = new Uint8Array(s.length);
    for (let i = 0; i < s.length; i++) u[i] = s.charCodeAt(i);
    return new Type(u.buffer);
  }

  function create(container, opts) {
    opts = opts || {};
    if (!window.THREE) throw new Error('Three.js yüklenemedi');
    const T = window.THREE;
    const probe = document.createElement('canvas');
    if (!(probe.getContext('webgl2') || probe.getContext('webgl'))) throw new Error('Tarayıcı WebGL desteklemiyor');

    const renderer = new T.WebGLRenderer({ antialias: true, alpha: true, preserveDrawingBuffer: !!opts.debug });
    renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
    renderer.shadowMap.enabled = true;
    renderer.shadowMap.type = T.PCFSoftShadowMap;
    renderer.outputColorSpace = T.SRGBColorSpace;
    renderer.toneMapping = T.ACESFilmicToneMapping;
    renderer.toneMappingExposure = 1.0;
    container.appendChild(renderer.domElement);

    const scene = new T.Scene();
    const camera = new T.PerspectiveCamera(30, 1, 1, 2000);

    scene.add(new T.HemisphereLight(0xffffff, 0x8a7f72, 1.15));
    const key = new T.DirectionalLight(0xfff6ea, 2.3);
    key.position.set(55, 110, 70);
    key.castShadow = true;
    key.shadow.mapSize.set(2048, 2048);
    Object.assign(key.shadow.camera, { left: -40, right: 40, top: 60, bottom: -30, near: 20, far: 300 });
    key.shadow.bias = -0.0004;
    key.shadow.normalBias = 0.02;
    key.shadow.radius = 4;
    scene.add(key);
    const rim = new T.DirectionalLight(0xdfe8ff, 1.3);
    rim.position.set(-70, 60, -60);
    scene.add(rim);
    const fill = new T.DirectionalLight(0xffffff, 0.5);
    fill.position.set(-30, 25, 90);
    scene.add(fill);

    // Masa: fotoğraftaki açık meşe
    function woodTexture() {
      const c = document.createElement('canvas'); c.width = c.height = 512;
      const g = c.getContext('2d');
      g.fillStyle = '#d6b388'; g.fillRect(0, 0, 512, 512);
      for (let i = 0; i < 140; i++) {
        const y = (i * 97.3) % 512, a = 0.04 + ((i * 37) % 9) / 100;
        g.strokeStyle = `rgba(${120 + (i * 13) % 40},${80 + (i * 7) % 30},40,${a})`;
        g.lineWidth = 1 + (i % 3);
        g.beginPath(); g.moveTo(0, y);
        for (let x = 0; x <= 512; x += 32) g.lineTo(x, y + Math.sin(x / 70 + i) * 4);
        g.stroke();
      }
      const t = new T.CanvasTexture(c); t.colorSpace = T.SRGBColorSpace; t.anisotropy = 4;
      return t;
    }
    const table = new T.Mesh(new T.CylinderGeometry(34, 34, 1.4, 96), new T.MeshStandardMaterial({ map: woodTexture(), roughness: 0.62 }));
    table.position.y = -0.7; table.receiveShadow = true;
    scene.add(table);

    function carbonTexture() {
      const c = document.createElement('canvas'); c.width = c.height = 64;
      const g = c.getContext('2d');
      g.fillStyle = '#1a1b1e'; g.fillRect(0, 0, 64, 64);
      for (let y = 0; y < 64; y += 8) for (let x = 0; x < 64; x += 8) {
        g.fillStyle = ((x + y) / 8) % 2 ? '#36383e' : '#222327';
        g.beginPath(); g.moveTo(x + 4, y); g.lineTo(x + 8, y + 4); g.lineTo(x + 4, y + 8); g.lineTo(x, y + 4); g.closePath(); g.fill();
      }
      const t = new T.CanvasTexture(c); t.colorSpace = T.SRGBColorSpace;
      t.wrapS = t.wrapT = T.RepeatWrapping;
      return t;
    }
    const palette = { white: 0xf0eee8, black: 0x1f2125, red: 0xe2412c, carbon: 0xffffff };
    function material(kind) {
      const m = new T.MeshStandardMaterial({ color: palette[kind], roughness: kind === 'black' ? 0.6 : 0.5, metalness: 0.02 });
      if (kind === 'carbon') { m.map = carbonTexture(); m.roughness = 0.42; }
      return m;
    }
    // STL'de UV yok: karbon desen için kutu izdüşümü
    function boxUV(geo) {
      const p = geo.attributes.position, n = geo.attributes.normal, uv = new Float32Array(p.count * 2), s = 0.25;
      for (let i = 0; i < p.count; i++) {
        const ax = Math.abs(n.getX(i)), ay = Math.abs(n.getY(i)), az = Math.abs(n.getZ(i));
        let u, v;
        if (ax >= ay && ax >= az) { u = p.getZ(i); v = p.getY(i); } else if (ay >= az) { u = p.getX(i); v = p.getZ(i); } else { u = p.getX(i); v = p.getY(i); }
        uv[i * 2] = u * s; uv[i * 2 + 1] = v * s;
      }
      geo.setAttribute('uv', new T.BufferAttribute(uv, 2));
    }

    const DATA = window.ARM_MODEL_PARTS;
    if (!DATA) throw new Error('Kol parçaları (arm-model-data.js) yüklenemedi');
    function partMesh(name, axisId) {
      const d = DATA[name];
      if (!d) { console.warn('Eksik parça:', name); return null; }
      const q = decode(d.p, Int16Array), pos = new Float32Array(q.length);
      for (let i = 0; i < q.length; i++) { const k = i % 3; pos[i] = d.min[k] + (q[i] + 32768) / 65535 * d.size[k]; }
      const geo = new T.BufferGeometry();
      geo.setAttribute('position', new T.BufferAttribute(pos, 3));
      geo.setAttribute('normal', new T.BufferAttribute(decode(d.n, Int8Array), 3, true));
      geo.setIndex(new T.BufferAttribute(decode(d.i, d.i32 ? Uint32Array : Uint16Array), 1));
      geo.computeBoundingSphere(); geo.computeBoundingBox();
      const kind = COLORS[name] || 'white';
      if (kind === 'carbon') boxUV(geo);
      const m = new T.Mesh(geo, material(kind));
      m.castShadow = true; m.receiveShadow = true;
      m.userData.axis = axisId; m.name = name;
      return m;
    }

    // Model: mm → sahne birimi (1 birim = 1 cm)
    const root = new T.Group(); root.scale.setScalar(0.1);
    scene.add(root);
    const nodes = {}, allMeshes = [];
    let parentNode = root, parentPivot = [0, 0, 0];
    RIG.forEach(r => {
      const parent = r.parent ? nodes[r.parent] : parentNode;
      const pp = r.parent ? nodes[r.parent].userData.pivot : parentPivot;
      const pv = r.pivot || pp;
      const node = new T.Group();
      node.position.set(pv[0] - pp[0], pv[1] - pp[1], pv[2] - pp[2]);
      node.userData.pivot = pv;
      parent.add(node);
      r.parts.forEach(name => {
        const m = partMesh(name, r.axisId);
        if (!m) return;
        m.position.set(-pv[0], -pv[1], -pv[2]);
        node.add(m); allMeshes.push(m);
      });
      nodes[r.id] = node;
      if (!r.parent) { parentNode = node; parentPivot = pv; }
    });
    if (opts.debug) RIG.forEach(r => { if (r.pivot) { const s = new T.Mesh(new T.SphereGeometry(4, 12, 8), new T.MeshBasicMaterial({ color: 0x00a0ff, depthTest: false })); s.renderOrder = 9; nodes[r.id].add(s); } });

    // --- Poz
    const START = (opts.angles || [67, 105, 65, 66, 97, 82, 90, 90]).slice();
    const target = START.slice(), current = START.slice();
    const reduceMotion = window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    function applyPose() {
      RIG.forEach(r => {
        const n = nodes[r.id];
        if (r.joint) n.rotation[r.axis] = r.sign * (current[r.joint - 1] - r.ref) * DEG;
        if (r.slide) {
          // parmaklar kremayer ile ağız ekseninde karşılıklı kayar
          const off = GRIP.open + (GRIP.close - GRIP.open) * Math.max(0, Math.min(180, current[0])) / 180;
          n.position.set(0, 0, 0);
          n.position[r.slide] = r.dir * off;
        }
      });
    }

    // --- Vurgulama
    let highlighted = 0, hovered = 0;
    const HL = new T.Color(0x3d7df0), NONE = new T.Color(0x000000);
    function paint() {
      allMeshes.forEach(m => {
        const ax = m.userData.axis, on = ax && (ax === highlighted || ax === hovered);
        m.material.emissive.copy(on ? HL : NONE);
        m.material.emissiveIntensity = on ? (ax === highlighted ? 0.4 : 0.2) : 0;
      });
      dirty = true;
    }
    function highlight(id) { highlighted = (id === 8 ? 7 : id) || 0; paint(); }

    // --- Kamera
    const VIEWS = { iso: [0.75, 1.2, 118], front: [0, 1.45, 112], side: [Math.PI / 2, 1.45, 112], top: [0.4, 0.08, 130], back: [Math.PI, 1.45, 112] };
    const cam = { theta: VIEWS.iso[0], phi: VIEWS.iso[1], dist: VIEWS.iso[2] }, camT = Object.assign({}, cam);
    const look = new T.Vector3(0, 23, 2);
    let dirty = true;
    function setView(name) { const v = VIEWS[name] || VIEWS.iso; camT.theta = v[0]; camT.phi = v[1]; camT.dist = v[2]; dirty = true; }
    if (opts.view) { setView(opts.view); Object.assign(cam, camT); }
    if (opts.cam) { camT.theta = opts.cam[0]; camT.phi = opts.cam[1]; camT.dist = opts.cam[2]; look.y = opts.cam[3]; Object.assign(cam, camT); }
    const el = renderer.domElement;
    el.style.touchAction = 'none';
    const pointers = new Map(); let downAt = null, moved = 0, pinch = 0, hoverTimer = 0;
    el.addEventListener('pointerdown', e => {
      el.setPointerCapture(e.pointerId); pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });
      downAt = { x: e.clientX, y: e.clientY }; moved = 0; container.classList.add('is-dragging');
    });
    el.addEventListener('pointermove', e => {
      const p = pointers.get(e.pointerId);
      if (!p) {
        const now = performance.now();
        if (now - hoverTimer > 120) { hoverTimer = now; updateHover(e); }
        return;
      }
      const dx = e.clientX - p.x, dy = e.clientY - p.y;
      p.x = e.clientX; p.y = e.clientY; moved += Math.abs(dx) + Math.abs(dy);
      if (pointers.size === 2) {
        const [a, b] = [...pointers.values()], d = Math.hypot(a.x - b.x, a.y - b.y);
        if (pinch) camT.dist = clamp(camT.dist * pinch / d, 45, 260);
        pinch = d; dirty = true; return;
      }
      camT.theta -= dx * 0.008; camT.phi = clamp(camT.phi - dy * 0.006, 0.08, 1.5); dirty = true;
    });
    function endPointer(e) {
      pointers.delete(e.pointerId); pinch = 0;
      if (!pointers.size) container.classList.remove('is-dragging');
      if (downAt && moved < 6 && e.type === 'pointerup') { const hit = pick(e); if (hit && opts.onPick) opts.onPick(hit); }
      downAt = null;
    }
    el.addEventListener('pointerup', endPointer);
    el.addEventListener('pointercancel', endPointer);
    el.addEventListener('pointerleave', () => { if (hovered) { hovered = 0; paint(); el.style.cursor = ''; } });
    el.addEventListener('wheel', e => { e.preventDefault(); camT.dist = clamp(camT.dist * (1 + Math.sign(e.deltaY) * 0.08), 45, 260); dirty = true; }, { passive: false });
    el.addEventListener('dblclick', () => setView('iso'));

    const ray = new T.Raycaster(), ndc = new T.Vector2();
    function pick(e) {
      const r = el.getBoundingClientRect();
      ndc.set(((e.clientX - r.left) / r.width) * 2 - 1, -((e.clientY - r.top) / r.height) * 2 + 1);
      ray.setFromCamera(ndc, camera);
      const hit = ray.intersectObjects(allMeshes, false)[0];
      return hit ? hit.object.userData.axis : 0;
    }
    function updateHover(e) {
      const ax = pick(e);
      if (ax !== hovered) { hovered = ax; paint(); el.style.cursor = ax ? 'pointer' : ''; }
    }
    function clamp(v, a, b) { return Math.max(a, Math.min(b, v)); }

    function resize() {
      const w = container.clientWidth, h = container.clientHeight;
      if (!w || !h) return;
      renderer.setSize(w, h, false);
      camera.aspect = w / h;
      camera.zoom = Math.min(1, camera.aspect / 1.0); // dar sahnede kolun tamamı sığsın
      camera.updateProjectionMatrix();
      dirty = true;
    }
    new ResizeObserver(resize).observe(container);
    resize();

    // Yalnızca bir şey değiştiğinde çiz: 880 bin üçgenlik modelde GPU'yu boşa yormaz
    let last = performance.now();
    function tick(now) {
      const dt = Math.min(0.05, (now - last) / 1000); last = now;
      const k = reduceMotion ? 1 : 1 - Math.exp(-dt * 9), kc = reduceMotion ? 1 : 1 - Math.exp(-dt * 7);
      let moving = false;
      for (let i = 0; i < 8; i++) { const d = target[i] - current[i]; if (Math.abs(d) > 0.01) { current[i] += d * k; moving = true; } else current[i] = target[i]; }
      ['theta', 'phi', 'dist'].forEach(p => { const d = camT[p] - cam[p]; if (Math.abs(d) > 1e-4) { cam[p] += d * kc; moving = true; } else cam[p] = camT[p]; });
      if ((moving || dirty) && !document.hidden) {
        camera.position.set(
          look.x + cam.dist * Math.sin(cam.phi) * Math.sin(cam.theta),
          look.y + cam.dist * Math.cos(cam.phi),
          look.z + cam.dist * Math.sin(cam.phi) * Math.cos(cam.theta));
        camera.lookAt(look);
        applyPose();
        renderer.render(scene, camera);
        dirty = false;
      }
      requestAnimationFrame(tick);
    }
    applyPose(); paint();
    requestAnimationFrame(tick);

    return {
      setAngles(angles) { angles.forEach((a, i) => { if (Number.isFinite(a)) target[i] = a; }); dirty = true; },
      highlight, setView
    };
  }

  window.Arm3D = { create, RIG, COLORS };
})();
