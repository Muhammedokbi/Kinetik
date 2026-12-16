// Kinetik sürüm paketi oluşturur: releases/v<sürüm>/Kinetik-v<sürüm>.exe
// Kullanım: node tools/build-release.js
// Gerekli: Node.js 25.5+ (node --build-sea). Exe, çalıştıran makinedeki node.exe üzerine kurulur.
'use strict';
const fs = require('node:fs');
const path = require('node:path');
const { execFileSync } = require('node:child_process');

const VERSION = '1.0.0';
const ROOT = path.resolve(__dirname, '..');
const OUT_DIR = path.join(ROOT, 'releases', `v${VERSION}`);
const BUILD_DIR = path.join(ROOT, 'tools', 'release', 'build');
const EXE = path.join(OUT_DIR, `Kinetik-v${VERSION}.exe`);

const ASSETS = [
  'index.html',
  'assets/app.css',
  'assets/arm-3d.js',
  'assets/arm-model-data.js',
  'assets/vendor/three.min.js',
  'examples/ornek-hareket-serisi.json'
];

fs.mkdirSync(OUT_DIR, { recursive: true });
fs.mkdirSync(BUILD_DIR, { recursive: true });
for (const rel of ASSETS) if (!fs.existsSync(path.join(ROOT, rel))) throw new Error(`Eksik dosya: ${rel}`);

const config = {
  main: path.join(ROOT, 'tools', 'release', 'launcher.js'),
  output: EXE,
  disableExperimentalSEAWarning: true,
  useCodeCache: false,
  useSnapshot: false,
  assets: Object.fromEntries(ASSETS.map(rel => [rel, path.join(ROOT, rel)]))
};
const configPath = path.join(BUILD_DIR, 'sea-config.json');
fs.writeFileSync(configPath, JSON.stringify(config, null, 2));

console.log('Exe derleniyor…');
execFileSync(process.execPath, ['--build-sea', configPath], { stdio: 'inherit' });

// Konsol penceresi açılmasın: PE başlığında alt sistemi CONSOLE (3) -> WINDOWS_GUI (2) yap.
const exe = fs.readFileSync(EXE);
const peOffset = exe.readUInt32LE(0x3c);
if (exe.toString('latin1', peOffset, peOffset + 4) !== 'PE\0\0') throw new Error('PE başlığı bulunamadı');
const optionalHeader = peOffset + 24;
const subsystemOffset = optionalHeader + 68;
const before = exe.readUInt16LE(subsystemOffset);
if (before === 3) {
  exe.writeUInt16LE(2, subsystemOffset);
  fs.writeFileSync(EXE, exe);
  console.log('Konsol penceresi kapatıldı (alt sistem: Windows GUI).');
} else {
  console.log('Alt sistem değeri', before, '- değiştirilmedi.');
}

// Arduino kodunu ve örnek dosyayı sürümün yanına koy
fs.mkdirSync(path.join(OUT_DIR, 'firmware', 'kinetik'), { recursive: true });
fs.copyFileSync(path.join(ROOT, 'firmware', 'kinetik', 'kinetik.ino'), path.join(OUT_DIR, 'firmware', 'kinetik', 'kinetik.ino'));
fs.copyFileSync(path.join(ROOT, 'examples', 'ornek-hareket-serisi.json'), path.join(OUT_DIR, 'ornek-hareket-serisi.json'));

const size = (fs.statSync(EXE).size / 1024 / 1024).toFixed(1);
console.log(`Hazır: ${path.relative(ROOT, EXE)} (${size} MB)`);
