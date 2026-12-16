// Kinetik masaüstü başlatıcı (Node.js tek dosyalık uygulama / SEA)
// - Sitenin dosyaları exe'nin içine gömülüdür (sea.getAsset).
// - 127.0.0.1 üzerinde sabit bir portta sunulur: Web Serial (Arduino bağlantısı) localhost'ta çalışır,
//   sabit port sayesinde kayıtlı pozlar (localStorage) exe kapanıp açılınca da korunur.
// - Edge/Chrome ayrı bir uygulama penceresi olarak açılır; pencere kapanınca uygulama da kapanır.
'use strict';
const http = require('node:http');
const fs = require('node:fs');
const path = require('node:path');
const os = require('node:os');
const { spawn } = require('node:child_process');

const APP_VERSION = '1.0.0';
const PORT = 47823;
const HOST = '127.0.0.1';
const PING_PATH = '/__kinetik';
const DATA_DIR = path.join(process.env.LOCALAPPDATA || os.tmpdir(), 'Kinetik');
const LOG_FILE = path.join(DATA_DIR, 'kinetik.log');

fs.mkdirSync(DATA_DIR, { recursive: true });
function log(...parts) {
  const line = `[${new Date().toISOString()}] ${parts.join(' ')}\n`;
  try { fs.appendFileSync(LOG_FILE, line); } catch (_) { /* günlük yazılamazsa sessiz geç */ }
  try { process.stdout.write(line); } catch (_) { /* konsolsuz exe */ }
}

let sea = null;
try { sea = require('node:sea'); } catch (_) { sea = null; }
const embedded = !!(sea && sea.isSea && sea.isSea());
const SITE_ROOT = path.resolve(__dirname, '..', '..'); // geliştirirken: depodaki dosyalar

const FILES = [
  'index.html',
  'assets/app.css',
  'assets/arm-3d.js',
  'assets/arm-model-data.js',
  'assets/vendor/three.min.js',
  'examples/ornek-hareket-serisi.json'
];
const TYPES = { '.html': 'text/html; charset=utf-8', '.css': 'text/css; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.json': 'application/json; charset=utf-8' };

const cache = new Map();
function readFile(rel) {
  if (cache.has(rel)) return cache.get(rel);
  const buf = embedded ? Buffer.from(sea.getRawAsset(rel)) : fs.readFileSync(path.join(SITE_ROOT, rel));
  cache.set(rel, buf);
  return buf;
}

function handle(req, res) {
  const url = new URL(req.url, `http://${HOST}:${PORT}`);
  if (url.pathname === PING_PATH) {
    res.writeHead(200, { 'content-type': 'application/json' });
    res.end(JSON.stringify({ app: 'kinetik', version: APP_VERSION }));
    return;
  }
  let rel = decodeURIComponent(url.pathname).replace(/^\/+/, '') || 'index.html';
  if (!FILES.includes(rel)) { res.writeHead(404, { 'content-type': 'text/plain; charset=utf-8' }); res.end('Bulunamadı'); return; }
  try {
    const body = readFile(rel);
    res.writeHead(200, {
      'content-type': TYPES[path.extname(rel)] || 'application/octet-stream',
      'cache-control': 'no-cache',
      'x-content-type-options': 'nosniff'
    });
    res.end(body);
  } catch (err) {
    log('Dosya okunamadı', rel, err.message);
    res.writeHead(500); res.end();
  }
}

function findBrowser() {
  const pf = process.env['ProgramFiles'] || 'C:\\Program Files';
  const pf86 = process.env['ProgramFiles(x86)'] || 'C:\\Program Files (x86)';
  const local = process.env.LOCALAPPDATA || '';
  const candidates = [
    path.join(pf86, 'Microsoft', 'Edge', 'Application', 'msedge.exe'),
    path.join(pf, 'Microsoft', 'Edge', 'Application', 'msedge.exe'),
    path.join(pf, 'Google', 'Chrome', 'Application', 'chrome.exe'),
    path.join(pf86, 'Google', 'Chrome', 'Application', 'chrome.exe'),
    path.join(local, 'Google', 'Chrome', 'Application', 'chrome.exe')
  ];
  return candidates.find(p => { try { return fs.statSync(p).isFile(); } catch (_) { return false; } });
}

function openWindow(onClosed) {
  const url = `http://${HOST}:${PORT}/`;
  const browser = findBrowser();
  if (!browser) {
    log('Edge/Chrome bulunamadı, varsayılan tarayıcı açılıyor. Arduino bağlantısı için Edge veya Chrome gerekir.');
    spawn('cmd.exe', ['/c', 'start', '', url], { windowsHide: true, detached: true, stdio: 'ignore' }).unref();
    return;
  }
  const profile = path.join(DATA_DIR, 'browser-profile');
  const child = spawn(browser, [
    `--app=${url}`,
    `--user-data-dir=${profile}`,
    '--no-first-run',
    '--no-default-browser-check',
    '--window-size=1440,900'
  ], { windowsHide: false, stdio: 'ignore' });
  log('Pencere açıldı:', path.basename(browser));
  child.on('exit', code => { log('Pencere kapandı, kod', code); if (onClosed) onClosed(); });
  child.on('error', err => { log('Tarayıcı başlatılamadı:', err.message); });
}

function alreadyRunning() {
  return new Promise(resolve => {
    const req = http.get({ host: HOST, port: PORT, path: PING_PATH, timeout: 800 }, res => {
      let body = '';
      res.on('data', c => { body += c; });
      res.on('end', () => { try { resolve(JSON.parse(body).app === 'kinetik'); } catch (_) { resolve(false); } });
    });
    req.on('error', () => resolve(false));
    req.on('timeout', () => { req.destroy(); resolve(false); });
  });
}

async function main() {
  log(`Kinetik ${APP_VERSION} başlıyor (gömülü dosyalar: ${embedded ? 'evet' : 'hayır'})`);
  if (await alreadyRunning()) {
    log('Uygulama zaten açık; yeni pencere açılıyor.');
    openWindow(() => process.exit(0));
    return;
  }
  const server = http.createServer(handle);
  server.on('error', err => {
    log('Sunucu başlatılamadı:', err.message, `(port ${PORT} başka bir program tarafından kullanılıyor olabilir)`);
    process.exit(1);
  });
  server.listen(PORT, HOST, () => {
    log(`Sunuluyor: http://${HOST}:${PORT}/`);
    // Test/otomasyon: KINETIK_HEADLESS=1 ise pencere açma, yalnızca sunucuyu çalıştır
    if (process.env.KINETIK_HEADLESS === '1') return;
    openWindow(() => { server.close(); process.exit(0); });
  });
}

process.on('uncaughtException', err => { log('Beklenmeyen hata:', err.stack || err.message); process.exit(1); });
main();
