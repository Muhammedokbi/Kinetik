<p align="center"><img src="assets/brand/kinetik-logo-512.png" width="112" alt="Kinetik logosu"></p>

<h1 align="center">Kinetik</h1>

8 servolu, 3D baskı robot kolu tarayıcıdan ya da masaüstü uygulamasından kontrol etmek için yapıldı. Eklemleri ayarlarsın, pozları kaydedersin ve hareket dizisini Arduino'ya oynatırsın. Ekrandaki 3D kol, gerçek kolun STL parçalarından oluşur ve her komutla birlikte hareket eder.

![Kinetik uygulaması](docs/images/uygulama.png)

## İndir: Sürüm 1.0.0

Exe'yi [GitHub Releases](https://github.com/Muhammedokbi/kol/releases/latest) sayfasından indir. Arduino kodu ve örnek dosya [releases/v1.0.0](releases/v1.0.0) klasöründe de var.

| Dosya | Ne işe yarar |
|---|---|
| `Kinetik-v1.0.0.exe` | Windows uygulaması (13.6 MB). Kurulum gerekmez, çift tıklayınca açılır. |
| `firmware/kinetik/kinetik.ino` | Arduino'ya yüklenecek hareket kodu (v4.0). |
| `ornek-hareket-serisi.json` | Uygulamaya yüklenebilen örnek hareket dizisi. |

Uygulama açılınca kendi penceresinde çalışır, pencereyi kapatınca kendisi de kapanır. Arduino bağlantısı için bilgisayarda Microsoft Edge veya Google Chrome bulunmalı. Windows 10 ve 11 ile birlikte Edge zaten gelir.

Exe imzalı değil. Windows ilk açılışta "Bilinmeyen yayımcı" uyarısı gösterebilir. "Ek bilgi" ve ardından "Yine de çalıştır" ile açabilirsin.

## Kolun parçaları

Ekrandaki model, `assets/3DTasarim` klasöründeki 36 STL dosyasının kendisidir. Parçalar montaj koordinatlarında oldukları için birebir yerlerine oturur.

| | |
|---|---|
| ![Sabit taban ve beş ayak](docs/images/parca-1-taban.png) | ![Döner taban](docs/images/parca-2-doner-taban.png) |
| **Sabit taban.** Kırmızı göbek ve beş siyah destek ayağı. Kol bunun üstünde durur. | **Döner taban (A6).** Beyaz kubbe ve iki yandaki omuz servo yuvaları. Tüm kolu dikey eksende döndürür. |
| ![Alt kol](docs/images/parca-3-alt-kol.png) | ![Dirsek ve üst kol](docs/images/parca-4-dirsek-ust-kol.png) |
| **Alt kol (A7 + A8).** İki omuz servosuyla birlikte öne ve arkaya eğilir. | **Dirsek ve üst kol (A4, A5).** Dirsek öne ve arkaya bükülür. Kırmızı tamburlu mafsal kolu yana büker. |
| ![Kafa](docs/images/parca-5-kafa.png) | ![Ağız mekanizması](docs/images/parca-6-agiz-mekanizmasi.png) |
| **Kafa (A3, A2).** Kafa aşağı ve yukarı eğilir. Kırmızı gövde ağzı kendi ekseninde döndürür. | **Ağız (A1).** Bir dişli iki kremayeri ters yönde iter, parmaklar birbirine doğru kayar. |

## Kolun birleşmiş son hali

| | |
|---|---|
| ![Birleşik kol, önden](docs/images/kol-birlesik-1.png) | ![Birleşik kol, yandan](docs/images/kol-birlesik-2.png) |

## Uygulamayla neler yapılır

- **Eklemleri ayarla.** Her eklemde bir kaydırıcı, 1 derecelik −/+ düğmeleri ve elle açı kutusu var. 3D kolda bir parçaya tıklayınca o eklem seçilir.
- **Pozları kaydet ve oynat.** "Pozu kaydet" o anki duruşu diziye ekler. "Oynat" diziyi sırayla Arduino'ya gönderir.
- **Pozları düzenle.** Pozların adı değiştirilebilir. Bir poza gidilebilir, poz o anki duruşla güncellenebilir ve sırası değiştirilebilir.
- **Dosyaya kaydet.** Dizi JSON dosyası olarak kaydedilip yüklenebilir.
- **Canlı izle.** Arduino bağlıyken 3D kol, kartın gönderdiği konumları gösterir.

## Arduino kurulumu

1. Servoları aşağıdaki pinlere bağla.
2. Servoları Arduino'nun 5 V çıkışından değil, yeterli akım veren harici bir kaynaktan besle. Kaynağın GND hattını Arduino'nun GND'siyle birleştir.
3. `firmware/kinetik/kinetik.ino` dosyasını Arduino IDE ile Arduino Uno'ya yükle.
4. Uygulamada "Arduino'ya bağlan" düğmesine bas ve kartın portunu seç.

| Eksen | Eklem | Pin |
|---|---|---|
| A1 | Ağız | D2 |
| A2 | Ağız döndüren | D3 |
| A3 | Kafa | D4 |
| A4 | Gövde ileri geri | D5 |
| A5 | Eklemli sol kol | D6 |
| A6 | Taban dönüşü | D7 |
| A7 | Omuz sağ motor | D8 |
| A8 | Omuz sol motor (ters montajlı) | D9 |

Yazılımsal durdurma USB bağlantısına bağlıdır. Gerçek acil durumda servoların enerjisini kesen fiziksel bir anahtar kullan.

### Hareket kodu v4.0

- **Yumuşak hareket.** Kol önce ivmesi sınırlı bir trapez profiliyle planlanır. Ardından hareketli ortalamayla S-eğrisine çevrilir. Kalkış ve duruş darbesizdir, hedef aşılmaz.
- **Titremesiz duruş.** Çıkıştaki hafif filtre son pürüzleri alır. Kol durunca servo sinyali sabitlenir.
- **Senkron omuz.** İki omuz motoru tek bir hareket profilinden sürülür, birbirine karşı itmez.
- **Sıçramasız açılış.** Kart son pozu kendi belleğine yazar. Her USB bağlantısında kart yeniden başlasa bile kol başlangıç pozuna sıçramaz, kaldığı yerden devam eder.
- **Kalıcı ayarlar.** Hız, ivme, yumuşatma, trim ve filtre ayarları `SAVE` komutuyla kalıcı olur.

Seri komutların tam listesi `kinetik.ino` dosyasının başında. Uygulamanın kullanmadığı yeni ayar komutları şunlar:

```
SMOOTH<n>:<ms>   Eksen yumuşatma süresi, 10-200 ms (örnek: SMOOTH1:160)
TRIM<n>:<deg>    Servo kalibrasyon payı, -20..20 (örnek: TRIM8:-1.5)
LINK:<ms>        Bilgisayar bu süre susarsa kolu yavaşça durdur (0 = kapalı)
SAVE / LOAD      Ayarları kaydet / yükle      FACTORY  Fabrika ayarları
PARK             Pozu hemen belleğe yaz       STAT?    Döngü süresi ve durum
```

## Geliştirme

Site sunucusuz çalışır. `index.html` dosyasını Edge veya Chrome ile açman yeterli. Arduino bağlantısı için sayfa `localhost` ya da HTTPS üzerinden açılmalı. Exe bunu kendisi sağlar.

| Klasör | İçerik |
|---|---|
| `index.html`, `assets/app.css` | Arayüz |
| `assets/arm-3d.js` | 3D sahne, eklem pivotları ve parça renkleri |
| `assets/arm-model-data.js` | STL dosyalarından üretilmiş sıkıştırılmış model |
| `assets/3DTasarim/` | Kolun STL parçaları |
| `firmware/kinetik/` | Arduino kodu |
| `desktop/` | Masaüstü uygulaması (Rust) |
| `assets/brand/` | Logo ve exe ikonu |
| `tools/` | Dönüştürme, görsel üretme ve sürüm derleme betikleri |

STL dosyaları değişirse modeli, görselleri ve exe'yi şu komutlarla yeniden üret:

```
node tools/stl2js.js assets/3DTasarim assets/arm-model-data.js
node tools/render/render-readme.js
node tools/build-release.js
```

Exe derlemek için [Rust](https://rustup.rs) ve Node.js gerekir. Önce bir kez `npm install` çalıştır. Masaüstü uygulaması dış paket kullanmaz; site dosyaları derleme sırasında exe'nin içine gömülür. Derlenen exe depoya konmaz, her sürümde Releases sayfasına yüklenir.

Bir eklem ekranda gerçek koldakinin tersine dönüyorsa `assets/arm-3d.js` içindeki `RIG` listesinde o eklemin `sign` değerini değiştir. Ağız ters çalışıyorsa aynı dosyadaki `GRIP` satırında `open` ve `close` değerlerini yer değiştir.

## Sürüm notları

### 1.0.0

- İlk masaüstü sürümü: Rust ile yazılmış, 13.6 MB'lık tek dosyalık Windows uygulaması.
- Kinetik logosu: uygulama ikonu, site ve README.
- Gerçek STL parçalarıyla 3D kol ön izlemesi.
- Tek ekrana sığan arayüz: 3D sahne, eklemler ve hareket dizisi birlikte görünür.
- Arduino hareket kodu v4.0: S-eğrisi hareket, titremesiz duruş, sıçramasız açılış, kalıcı ayarlar.
