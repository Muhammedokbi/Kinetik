// Kinetik sürüm paketi oluşturur: releases/v<sürüm>/Kinetik-v<sürüm>.exe
// Kullanım: node tools/build-release.js
// Gerekli: Rust (https://rustup.rs). Masaüstü uygulamasının kaynağı desktop/ klasöründedir;
// sitenin dosyaları derleme sırasında exe'nin içine gömülür.
'use strict';
const fs = require('node:fs');
const path = require('node:path');
const os = require('node:os');
const { execFileSync } = require('node:child_process');
const { rcedit } = require('rcedit');

const ROOT = path.resolve(__dirname, '..');
const CRATE = path.join(ROOT, 'desktop');
const cargoToml = fs.readFileSync(path.join(CRATE, 'Cargo.toml'), 'utf8');
const VERSION = /^version\s*=\s*"([^"]+)"/m.exec(cargoToml)[1];
const OUT_DIR = path.join(ROOT, 'releases', `v${VERSION}`);
const EXE = path.join(OUT_DIR, `Kinetik-v${VERSION}.exe`);

// rustup kurulumu PATH'e henüz eklenmemiş olabilir
const cargoBin = path.join(os.homedir(), '.cargo', 'bin');
const env = { ...process.env, PATH: `${process.env.PATH}${path.delimiter}${cargoBin}` };

async function main() {
console.log(`Kinetik ${VERSION} derleniyor…`);
execFileSync('cargo', ['build', '--release'], { cwd: CRATE, stdio: 'inherit', env });

fs.mkdirSync(path.join(OUT_DIR, 'firmware', 'kinetik'), { recursive: true });
fs.copyFileSync(path.join(CRATE, 'target', 'release', 'kinetik.exe'), EXE);
// Logo ve sürüm bilgisi (Gezgin'de ve görev çubuğunda görünür)
await rcedit(EXE, {
  icon: path.join(ROOT, 'assets', 'brand', 'kinetik.ico'),
  'file-version': VERSION,
  'product-version': VERSION,
  'version-string': {
    ProductName: 'Kinetik',
    FileDescription: 'Kinetik - robot kol kontrolü',
    CompanyName: 'Kinetik',
    LegalCopyright: 'Kinetik',
    OriginalFilename: `Kinetik-v${VERSION}.exe`,
    InternalName: 'kinetik'
  }
});
// Arduino kodunu ve örnek dosyayı sürümün yanına koy
fs.copyFileSync(path.join(ROOT, 'firmware', 'kinetik', 'kinetik.ino'), path.join(OUT_DIR, 'firmware', 'kinetik', 'kinetik.ino'));
fs.copyFileSync(path.join(ROOT, 'examples', 'ornek-hareket-serisi.json'), path.join(OUT_DIR, 'ornek-hareket-serisi.json'));

const size = (fs.statSync(EXE).size / 1024 / 1024).toFixed(1);
console.log(`Hazır: ${path.relative(ROOT, EXE)} (${size} MB)`);
}

main().catch(err => { console.error(err); process.exit(1); });
