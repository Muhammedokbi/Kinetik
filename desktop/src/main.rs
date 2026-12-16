//! Kinetik masaüstü uygulaması.
//!
//! - Sitenin dosyaları derleme sırasında exe'nin içine gömülür (include_bytes!).
//! - 127.0.0.1:47823 üzerinde sunulur. Web Serial (Arduino bağlantısı) localhost'ta çalışır;
//!   sabit port sayesinde kayıtlı pozlar (localStorage) uygulama kapanıp açılınca da korunur.
//! - Edge/Chrome uygulama penceresi olarak açılır. Tarayıcı süreci pencereyi başka bir sürece
//!   devredebildiği için süreç izlenmez; bunun yerine sayfa /__kinetik/live adresine canlı bir
//!   bağlantı (EventSource) açar. Açık pencere kalmayınca uygulama kendini kapatır.
#![windows_subsystem = "windows"]

use std::fs::{self, OpenOptions};
use std::io::{Read, Write};
use std::net::{Shutdown, TcpListener, TcpStream};
use std::path::PathBuf;
use std::process::Command;
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::sync::OnceLock;
use std::thread;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

const APP_VERSION: &str = env!("CARGO_PKG_VERSION");
const HOST: &str = "127.0.0.1";
const PORT: u16 = 47823;
const PING_PATH: &str = "/__kinetik";
const LIVE_PATH: &str = "/__kinetik/live";

/// Pencere kapandıktan sonra (ya da sayfa yenilenirken) kapanmadan önce beklenen süre.
const CLOSE_GRACE: Duration = Duration::from_secs(6);
/// Hiç pencere bağlanmazsa (tarayıcı açılamadıysa) uygulamanın açık kalacağı süre.
const FIRST_CONNECT_TIMEOUT: Duration = Duration::from_secs(120);
/// Canlı bağlantıya yazma aralığı; kapanan pencere bu sürede fark edilir.
const LIVE_TICK: Duration = Duration::from_secs(2);

struct Asset {
    path: &'static str,
    mime: &'static str,
    body: &'static [u8],
}

macro_rules! asset {
    ($path:literal, $mime:literal) => {
        Asset { path: $path, mime: $mime, body: include_bytes!(concat!("../../", $path)) }
    };
}

static ASSETS: &[Asset] = &[
    asset!("index.html", "text/html; charset=utf-8"),
    asset!("assets/app.css", "text/css; charset=utf-8"),
    asset!("assets/arm-3d.js", "text/javascript; charset=utf-8"),
    asset!("assets/arm-model-data.js", "text/javascript; charset=utf-8"),
    asset!("assets/vendor/three.min.js", "text/javascript; charset=utf-8"),
    asset!("assets/brand/kinetik-logo.svg", "image/svg+xml"),
    asset!("examples/ornek-hareket-serisi.json", "application/json; charset=utf-8"),
];

/// Sayfaya eklenen küçük betik: pencere açık olduğu sürece uygulamayı ayakta tutar.
const LIVE_SNIPPET: &str = "<script>(function(){try{new EventSource('/__kinetik/live');}catch(e){}})();</script>\n";

static LIVE: AtomicUsize = AtomicUsize::new(0);
static EVER_CONNECTED: AtomicBool = AtomicBool::new(false);
static INDEX_HTML: OnceLock<Vec<u8>> = OnceLock::new();

fn data_dir() -> PathBuf {
    let base = std::env::var_os("LOCALAPPDATA").map(PathBuf::from).unwrap_or_else(std::env::temp_dir);
    base.join("Kinetik")
}

fn log(msg: &str) {
    let secs = SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_secs()).unwrap_or(0);
    let line = format!("[{}] {}\n", secs, msg);
    let dir = data_dir();
    let _ = fs::create_dir_all(&dir);
    if let Ok(mut f) = OpenOptions::new().create(true).append(true).open(dir.join("kinetik.log")) {
        let _ = f.write_all(line.as_bytes());
    }
}

fn index_html() -> &'static [u8] {
    INDEX_HTML.get_or_init(|| {
        let src = String::from_utf8_lossy(ASSETS[0].body);
        match src.rfind("</body>") {
            Some(i) => format!("{}{}{}", &src[..i], LIVE_SNIPPET, &src[i..]).into_bytes(),
            None => format!("{}{}", src, LIVE_SNIPPET).into_bytes(),
        }
    })
}

fn send(stream: &mut TcpStream, status: &str, mime: &str, body: &[u8], head_only: bool) {
    let header = format!(
        "HTTP/1.1 {status}\r\nContent-Type: {mime}\r\nContent-Length: {}\r\nCache-Control: no-cache\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
        body.len()
    );
    let _ = stream.write_all(header.as_bytes());
    if !head_only {
        let _ = stream.write_all(body);
    }
    let _ = stream.flush();
}

/// Sayfanın canlı bağlantısı: bağlantı koptuğunda (pencere kapandı) sayaç düşer.
fn serve_live(mut stream: TcpStream) {
    let header = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-cache\r\nConnection: keep-alive\r\n\r\nretry: 1000\n\n";
    if stream.write_all(header.as_bytes()).is_err() {
        return;
    }
    LIVE.fetch_add(1, Ordering::SeqCst);
    EVER_CONNECTED.store(true, Ordering::SeqCst);
    loop {
        thread::sleep(LIVE_TICK);
        if stream.write_all(b": ok\n\n").and_then(|_| stream.flush()).is_err() {
            break;
        }
    }
    LIVE.fetch_sub(1, Ordering::SeqCst);
}

fn handle(mut stream: TcpStream) {
    let _ = stream.set_read_timeout(Some(Duration::from_secs(10)));
    let mut buf = Vec::with_capacity(2048);
    let mut chunk = [0u8; 2048];
    // İstek başlığının sonuna kadar oku (gövde beklenmiyor; yalnızca GET/HEAD).
    loop {
        match stream.read(&mut chunk) {
            Ok(0) => return,
            Ok(n) => {
                buf.extend_from_slice(&chunk[..n]);
                if buf.windows(4).any(|w| w == b"\r\n\r\n") {
                    break;
                }
                if buf.len() > 16 * 1024 {
                    return;
                }
            }
            Err(_) => return,
        }
    }
    let req = String::from_utf8_lossy(&buf);
    let mut parts = req.lines().next().unwrap_or("").split_whitespace();
    let method = parts.next().unwrap_or("");
    let target = parts.next().unwrap_or("/");
    let path = target.split(['?', '#']).next().unwrap_or("/");

    if method != "GET" && method != "HEAD" {
        send(&mut stream, "405 Method Not Allowed", "text/plain; charset=utf-8", b"", false);
        return;
    }
    let head_only = method == "HEAD";

    if path == LIVE_PATH {
        let _ = stream.set_read_timeout(None);
        serve_live(stream);
        return;
    }
    if path == PING_PATH {
        let body = format!("{{\"app\":\"kinetik\",\"version\":\"{APP_VERSION}\"}}");
        send(&mut stream, "200 OK", "application/json", body.as_bytes(), head_only);
        return;
    }
    let rel = path.trim_start_matches('/');
    let rel = if rel.is_empty() { "index.html" } else { rel };
    match ASSETS.iter().find(|a| a.path == rel) {
        Some(a) if a.path == "index.html" => send(&mut stream, "200 OK", a.mime, index_html(), head_only),
        Some(a) => send(&mut stream, "200 OK", a.mime, a.body, head_only),
        None => send(&mut stream, "404 Not Found", "text/plain; charset=utf-8", "Bulunamadı".as_bytes(), head_only),
    }
    let _ = stream.shutdown(Shutdown::Write);
}

/// Aynı portta zaten bir Kinetik çalışıyor mu?
fn already_running() -> bool {
    let addr = format!("{HOST}:{PORT}");
    let Ok(addr) = addr.parse() else { return false };
    let Ok(mut s) = TcpStream::connect_timeout(&addr, Duration::from_millis(800)) else { return false };
    let _ = s.set_read_timeout(Some(Duration::from_millis(1500)));
    let req = format!("GET {PING_PATH} HTTP/1.1\r\nHost: {HOST}\r\nConnection: close\r\n\r\n");
    if s.write_all(req.as_bytes()).is_err() {
        return false;
    }
    let mut out = String::new();
    let _ = s.read_to_string(&mut out);
    out.contains("\"app\":\"kinetik\"")
}

fn find_browser() -> Option<PathBuf> {
    let env = |k: &str, d: &str| std::env::var_os(k).map(PathBuf::from).unwrap_or_else(|| PathBuf::from(d));
    let pf = env("ProgramFiles", r"C:\Program Files");
    let pf86 = env("ProgramFiles(x86)", r"C:\Program Files (x86)");
    let local = env("LOCALAPPDATA", "");
    [
        pf86.join(r"Microsoft\Edge\Application\msedge.exe"),
        pf.join(r"Microsoft\Edge\Application\msedge.exe"),
        pf.join(r"Google\Chrome\Application\chrome.exe"),
        pf86.join(r"Google\Chrome\Application\chrome.exe"),
        local.join(r"Google\Chrome\Application\chrome.exe"),
    ]
    .into_iter()
    .find(|p| p.is_file())
}

fn open_window() {
    use std::os::windows::process::CommandExt;
    const CREATE_NO_WINDOW: u32 = 0x0800_0000;
    let url = format!("http://{HOST}:{PORT}/");
    match find_browser() {
        Some(browser) => {
            let profile = data_dir().join("browser-profile");
            let res = Command::new(&browser)
                .arg(format!("--app={url}"))
                .arg(format!("--user-data-dir={}", profile.display()))
                .args(["--no-first-run", "--no-default-browser-check", "--window-size=1440,900"])
                .spawn();
            match res {
                Ok(_) => log(&format!("Pencere açıldı: {}", browser.display())),
                Err(e) => log(&format!("Tarayıcı başlatılamadı: {e}")),
            }
        }
        None => {
            log("Edge/Chrome bulunamadı; varsayılan tarayıcı açılıyor (Arduino bağlantısı için Edge veya Chrome gerekir).");
            let _ = Command::new("cmd").args(["/c", "start", "", &url]).creation_flags(CREATE_NO_WINDOW).spawn();
        }
    }
}

/// Açık pencere kalmayınca uygulamayı kapatır.
fn watch_lifetime() {
    let started = Instant::now();
    let mut idle_since: Option<Instant> = None;
    loop {
        thread::sleep(Duration::from_millis(500));
        if LIVE.load(Ordering::SeqCst) > 0 {
            idle_since = None;
            continue;
        }
        if !EVER_CONNECTED.load(Ordering::SeqCst) {
            if started.elapsed() > FIRST_CONNECT_TIMEOUT {
                log("Hiç pencere bağlanmadı; kapanıyor.");
                std::process::exit(0);
            }
            continue;
        }
        let since = *idle_since.get_or_insert_with(Instant::now);
        if since.elapsed() > CLOSE_GRACE {
            log("Pencere kapandı; uygulama kapanıyor.");
            std::process::exit(0);
        }
    }
}

fn main() {
    log(&format!("Kinetik {APP_VERSION} başlıyor"));
    let headless = std::env::var("KINETIK_HEADLESS").map(|v| v == "1").unwrap_or(false);

    let listener = match TcpListener::bind((HOST, PORT)) {
        Ok(l) => l,
        Err(e) => {
            if already_running() {
                log("Uygulama zaten açık; yeni pencere açılıyor.");
                if !headless {
                    open_window();
                }
            } else {
                log(&format!("Sunucu başlatılamadı: {e} (port {PORT} başka bir program tarafından kullanılıyor olabilir)"));
            }
            return;
        }
    };
    log(&format!("Sunuluyor: http://{HOST}:{PORT}/"));

    if !headless {
        thread::spawn(watch_lifetime);
        open_window();
    }
    for stream in listener.incoming().flatten() {
        thread::spawn(move || handle(stream));
    }
}
