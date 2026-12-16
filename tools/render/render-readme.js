// README görsellerini üretir: node tools/render/render-readme.js
// Edge (headless) ile tools/render/parts.html sayfasını çizip docs/images altına PNG kaydeder.
const { execFileSync } = require('node:child_process');
const path = require('node:path');
const fs = require('node:fs');
const ROOT = path.resolve(__dirname, '..', '..');
const EDGE = 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe';
const page = 'file:///' + path.join(ROOT, 'tools', 'render', 'parts.html').split(path.sep).map(encodeURIComponent).join('/').replace(/^C%3A/, 'C:');
const shots = [
  ['parca-1-taban.png', ['Fixed base', 'Support Leg_1', 'Support Leg_2', 'Support Leg_3', 'Support Leg_4', 'Support Leg_5'], 0.6, 1.05],
  ['parca-2-doner-taban.png', ['Rotating base', 'Rotating base central cover', 'Rotating base adapter for servo1', 'Rotating base adapter for servo2'], 0.7, 1.05],
  ['parca-3-alt-kol.png', ['Forearm rotation joint_1', 'Forearm rotation joint_2', 'Forearm for servo', 'Forearm part for shaft'], 1.0, 1.3],
  ['parca-4-dirsek-ust-kol.png', ['Forearm–Arm joint_1', 'Forearm–Arm joint_2', 'Forearm–Arm joint_3', 'Forearm–Arm joint_4', 'Forearm–Arm joint_5', 'Arm part for servos', 'Arm part for shafts'], 0.7, 1.3],
  ['parca-5-kafa.png', ['Gripper joint (servo)', 'Gripper joint (shaft)', 'Gripper joint connector', 'Servo mount for gripper rotation', 'Gripper cover', 'Rotary Body of the Gripper', 'Gripper servo housing (rotary part)'], 0.9, 1.2],
  ['parca-6-agiz-mekanizmasi.png', ['Gripper shaft support', 'Gripper rack and shaft housing', 'Rack gear housing', 'Gripper gear', 'Rack gear_1', 'Rack gear_2', 'Gripper finger_1', 'Gripper finger_2'], 0.5, 1.0]
];
const all = Object.keys(require('vm').runInNewContext(fs.readFileSync(path.join(ROOT, 'assets', 'arm-model-data.js'), 'utf8').replace('window.ARM_MODEL_PARTS=', 'globalThis.x=') + ';x', {}));
shots.push(['kol-birlesik-1.png', all, 0.75, 1.2, 1000, 1200]);
shots.push(['kol-birlesik-2.png', all, -0.9, 1.25, 1000, 1200]);
fs.mkdirSync(path.join(ROOT, 'docs', 'images'), { recursive: true });
for (const [file, parts, theta, phi, w = 900, h = 650] of shots) {
  const url = `${page}?parts=${parts.map(encodeURIComponent).join(',')}&theta=${theta}&phi=${phi}&w=${w}&h=${h}&pad=${w > h ? 1.0 : 0.82}`;
  const out = path.join(ROOT, 'docs', 'images', file);
  execFileSync(EDGE, ['--headless=new', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--allow-file-access-from-files', '--hide-scrollbars', `--window-size=${w},${h}`, '--virtual-time-budget=20000', `--screenshot=${out}`, url], { stdio: 'ignore' });
  console.log(file, fs.existsSync(out) ? Math.round(fs.statSync(out).size / 1024) + ' KB' : 'YOK');
}
